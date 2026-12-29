/* chiaki/core_bridge.cpp - one local Remote Play session behind the optional C interface. */
#include "core_bridge.h"

#include <libchiaking/chiaki_ng.hpp>
#include <libchiaking/platform/default.hpp>
#include <libchiaking/testing/in_memory_console_store.hpp>
#include <libchiaking/testing/in_memory_credential_store.hpp>
#include <libchiaking/testing/in_memory_record_store.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace ck = libchiaking;
namespace pad = ck::controllers;
namespace media = ck::media;
namespace play = ck::play;
namespace consoles = ck::consoles;

static std::optional<play::Preferences> preferences(const stream_settings_t &stream) {
    media::VideoCodec codec;
    switch (stream.codec) {
        case CODEC_H264: codec = media::VideoCodec::h264; break;
        case CODEC_H265: codec = media::VideoCodec::h265; break;
        case CODEC_H265_HDR: codec = media::VideoCodec::h265_hdr; break;
        default: return {};
    }
    if (stream.height <= 0 || stream.fps <= 0 || stream.bitrate_kbps <= 0) return {};
    const auto picture =
        play::PictureRequest::create(static_cast<uint32_t>(stream.height), static_cast<uint32_t>(stream.fps),
                                     static_cast<uint32_t>(stream.bitrate_kbps), codec);
    if (!picture || picture->width() != static_cast<unsigned>(stream.width)) return {};
    play::Preferences result;
    result.picture = *picture;
    result.sound = play::SoundRequest::create(2)->with_audio_profiles(false);
    result.output = *play::OutputRequest::create(1920, false);
    return result;
}

/* Retry an unanswered or refused local request via PSN. Keep PIN, protocol and in-use errors local. */
static session_event_t quit_event(const play::Outcome &outcome) {
    using cause = play::EndReason::Cause;
    using reason = play::ConsoleQuit::Reason;
    session_event_t event{};
    event.type = SESSION_EV_QUIT;
    const auto failure = outcome.cause();
    const auto quit = outcome.quit() ? outcome.quit()->reason() : reason::stopped;
    const char *why = "The console closed the connection";
    if (outcome.media_fault()) {
        why = "The TV could not play the stream";
    } else if (failure == cause::session_request_in_use || quit == reason::console_in_use) {
        why = "Remote Play is already in use";
    } else if (failure == cause::session_request_version_mismatch || quit == reason::remote_play_version_mismatch) {
        why = "The console requires a different Remote Play version";
    } else if (failure == cause::pairing_rejected || failure == cause::unpaired_console) {
        why = "Pair the console again with its PIN";
    } else if (failure == cause::login_pin_rejected) {
        why = "The console rejected the login PIN";
    } else if (failure == cause::session_request_connection_refused || failure == cause::session_request_timeout ||
               failure == cause::session_request_network_failure || failure == cause::session_request_refused ||
               quit == reason::session_request_connection_refused || quit == reason::session_request_unknown) {
        why = "The console refused or did not answer: if it is on, pair it again with its PIN";
        event.unreachable = !outcome.was_left();
    }
    std::snprintf(event.reason, sizeof(event.reason), "%s", why);
    return event;
}

/* Only the main thread touches the tracker. Changes requested by the console arrive on the session thread. */
struct controller_input {
    std::atomic<bool> reset{}, tilt{ true }, deadband{ true };
    pad::MotionTracker tracker;
    bool tracking{};
    uint32_t sequence{}, timestamp{}, elapsed{};

    pad::ControllerState read(const session_pad_t &input) {
        pad::ControllerState state;
        state.buttons = input.buttons & pad::ControllerState::button_mask;
        state.left_x = input.left_x;
        state.left_y = input.left_y;
        state.right_x = input.right_x;
        state.right_y = input.right_y;
        state.l2 = input.l2;
        state.r2 = input.r2;
        if (input.touch_down) state.touches[0] = { 0, input.touch_x, input.touch_y };
        if (!input.motion) {
            tracking = false;
            return state;
        }
        if (!tracking || static_cast<int32_t>(input.motion_seq - sequence) < 0) {
            tracker = {};
            elapsed = 0;
            tracking = false;
        }
        if (reset.exchange(false)) tracker.recentre();
        if (!tracking || input.motion_seq != sequence) {
            /* Never integrate a pause in forwarding or a device change. */
            constexpr uint32_t max_gap_us = 100000;
            const auto delta = input.motion_ts - timestamp;
            if (tracking && delta <= max_gap_us) elapsed += delta;
            const auto time = std::chrono::microseconds(elapsed);
            tracker.set_tilt_correction(tilt.load());
            tracker.set_angular_velocity_deadband(deadband.load());
            tracker.accelerometer({ input.accel_x, input.accel_y, input.accel_z }, time);
            tracker.gyroscope({ input.gyro_x, input.gyro_y, input.gyro_z }, time);
            tracking = true;
            timestamp = input.motion_ts;
            sequence = input.motion_seq;
        }
        tracker.apply(state);
        return state;
    }
};

struct session_core final : media::MediaSink, play::SessionEvents, private play::DatacenterStore {
    session_core_sink_t sink;
    controller_input input;
    bool audio_ready{}, blocked{}, resting{};
    std::atomic<play::Session *> running{};

    /* The library borrows the platform and stores. Destroy the session and library before either goes away. */
    ck::platform::DefaultPlatform platform;
    ck::testing::InMemoryCredentialStore credentials{ platform.threading() };
    ck::testing::InMemoryConsoleStore consoles_store{ platform.threading() };
    ck::testing::InMemoryRecordStore records{ platform.threading() };
    std::optional<ck::ChiakiNg> core;
    std::shared_ptr<ck::users::PsUser> player;
    std::shared_ptr<consoles::Console> console;
    std::shared_ptr<play::Session> session;

    explicit session_core(const session_core_sink_t &callbacks) : sink(callbacks) {}

    /* The API takes a cloud store even for a LAN-only client. */
    auto load(ck::catalog::ServiceGeneration)
        -> ck::Expected<std::vector<play::DatacenterMeasurement>, Error> override {
        return std::vector<play::DatacenterMeasurement>{};
    }
    auto save(ck::catalog::ServiceGeneration, std::span<const play::DatacenterMeasurement>)
        -> ck::Expected<void, Error> override {
        return {};
    }

    bool prepare(const config_host_t &host) {
        if (!host.addr[0] || !std::memchr(host.addr, 0, sizeof(host.addr))) return false;
        const auto generation = host.is_ps5 ? consoles::Generation::ps5 : consoles::Generation::ps4;
        const auto address = consoles::Host::create(host.addr, generation);
        const auto mac = consoles::HardwareId::from_bytes(std::as_bytes(std::span(host.server_mac)));
        auto keys = consoles::PairingKeys::create(std::as_bytes(std::span(host.rp_regist_key)),
                                                  std::as_bytes(std::span(host.rp_key)), 0);
        if (!address || address->is_name() || address->is_ipv6() || !mac || !keys) return false;
        const auto account = ck::AccountId::from_bytes(std::as_bytes(std::span(host.psn_account_id)));
        if (!account.value()) return false;
        if (!consoles_store.save(consoles::SavedConsole{ *mac, consoles::Firmware::newest(generation),
                                                         consoles::ConsoleName::of(generation), *address }) ||
            !consoles_store.save(consoles::SavedPairing{ account, *mac, std::move(*keys), std::nullopt }))
            return false;
        auto opened = ck::ChiakiNg::open(platform.factory(), { credentials, consoles_store, *this, nullptr, records });
        if (!opened) return false;
        core.emplace(std::move(*opened));
        auto user = core->users().add_home_user(account, "Local player");
        if (!user || !core->consoles().remember_saved()) return false;
        player = std::move(*user);
        console = core->consoles().find(*mac);
        return console != nullptr;
    }

    void attach(std::shared_ptr<play::Session> started) noexcept {
        session = std::move(started);
        running.store(session.get());
    }

    void on_state(play::SessionState state) override {
        if (state != play::SessionState::playing) return;
        session_event_t event{};
        event.type = SESSION_EV_CONNECTED;
        event.progress = 100;
        sink.event(&event);
    }

    void on_connect_progress(const play::ConnectProgress &progress) override {
        session_event_t event{};
        event.type = SESSION_EV_PROGRESS;
        switch (progress.step) {
            case play::ConnectStep::requesting_session: event.progress = 25; break;
            case play::ConnectStep::opening_control: event.progress = 50; break;
            case play::ConnectStep::measuring_connection: event.progress = 70; break;
            case play::ConnectStep::starting_stream: event.progress = 90; break;
            default: event.progress = 10; break;
        }
        sink.event(&event);
    }

    void on_ended(const play::Outcome &outcome) override {
        const auto event = quit_event(outcome);
        sink.event(&event);
    }

    void on_login_pin_needed(bool) override {
        session_event_t event{};
        event.type = SESSION_EV_LOGIN_PIN;
        sink.event(&event);
    }

    void on_picture_blocked(bool value) override {
        if (std::exchange(blocked, value) && !value) {
            if (auto *live = running.load()) static_cast<void>(live->request_keyframe());
        }
    }

    void on_stream_description(const media::StreamDescription &description) override {
        audio_ready = set_format(description.audio);
    }

    bool set_format(const media::AudioFormat &format) const {
        return format.channels == 2 && format.bits == 16 && format.rate == 48000 && format.frame_size &&
               sink.format(format.channels, format.bits, format.rate, format.frame_size);
    }

    media::AudioResult on_audio(const media::AudioUnit &unit) override {
        if (unit.voice || unit.controller_speaker) return {};
        if (unit.kind == media::AudioUnit::Kind::format) {
            audio_ready = !unit.raw_pcm && set_format(unit.format);
            if (audio_ready) return {};
        } else if (audio_ready && !unit.raw_pcm && !unit.bytes.empty() &&
                   sink.audio(reinterpret_cast<const uint8_t *>(unit.bytes.data()), unit.bytes.size())) {
            return {};
        }
        return { media::AudioVerdict::failed, 0 };
    }

    media::VideoResult on_video(const media::VideoUnit &unit) override {
        const auto &frame = unit.frame();
        const auto header = unit.profile_header();
        /* Preserve codec setup even if a profile change falls in a scene with display prohibited. */
        if (!frame.profile_header() && !header.empty() &&
            !sink.video(reinterpret_cast<const uint8_t *>(header.data()), header.size(), 0, false))
            return { media::VideoVerdict::dropped, 0 };
        if (!frame.profile_header()) {
            if (blocked) return {};
            if (frame.suppress_presentation()) return { media::VideoVerdict::dropped, 0 };
        }
        if (!sink.video(reinterpret_cast<const uint8_t *>(frame.bytes().data()), frame.size(), frame.frames_lost(),
                        frame.recovered()))
            return { media::VideoVerdict::dropped, 0 };
        return {};
    }

    void on_video_gap() override {} /* Core owns loss reports and keyframe requests. */

    void on_feedback(const pad::ControllerFeedback &feedback) override {
        if (!feedback.seat.is_first()) return;
        if (const auto *motors = std::get_if<pad::Rumble>(&feedback.fact)) {
            session_event_t event{};
            event.type = SESSION_EV_RUMBLE;
            event.rumble_left = motors->left;
            event.rumble_right = motors->right;
            sink.event(&event);
        } else if (const auto *audio = std::get_if<pad::HapticAudio>(&feedback.fact)) {
            if (sink.haptics && audio->playable())
                sink.haptics(reinterpret_cast<const uint8_t *>(audio->pcm.data()), audio->pcm.size());
        } else if (std::holds_alternative<pad::MotionReset>(feedback.fact)) {
            input.reset = true;
        } else if (const auto *settings = std::get_if<pad::MotionSettings>(&feedback.fact)) {
            input.tilt = settings->tilt_correction != 0;
            input.deadband = settings->angular_velocity_deadband != 0;
        }
    }
};

extern "C" unsigned session_core_abi(void) { return HOTARU_CORE_ABI; }

extern "C" session_core_t *session_core_start(const config_host_t *host, const stream_settings_t *stream,
                                              const session_core_sink_t *sink) {
    if (!host || !stream || !sink || !sink->event || !sink->video || !sink->format || !sink->audio) return nullptr;
    try {
        const auto settings = preferences(*stream);
        if (!settings) return nullptr;
        auto core = std::make_unique<session_core>(*sink);
        if (!core->prepare(*host)) return nullptr;
        auto started = core->core->play().start_on_console(core->player, core->console, *settings, *core, *core);
        if (!started) return nullptr;
        core->attach(std::move(*started));
        return core.release();
    } catch (...) { return nullptr; }
}

extern "C" void session_core_stop(session_core_t *core) {
    if (!core) return;
    core->running = nullptr;
    /* A second leave would cancel the short control-channel flush for rest mode. */
    try {
        if (!core->resting) core->session->leave();
    } catch (...) { core->session->leave_for_host_sleep(false); }
    try {
        core->session->wait_until_ended();
    } catch (...) {
        /* Even on a host failure, join via the session destructor while the callback target is still alive. */
        core->session->leave_for_host_sleep(false);
        core->session.reset();
        core->console.reset();
        core->player.reset();
        core->core.reset();
    }
    delete core;
}

extern "C" void session_core_pad(session_core_t *core, const session_pad_t *input) {
    if (!core || !input) return;
    try {
        static_cast<void>(core->session->controllers().send(pad::SeatNumber::first(), core->input.read(*input)));
    } catch (...) {}
}

extern "C" void session_core_pin(session_core_t *core, const char *pin) {
    if (!core || !pin) return;
    try {
        if (auto code = ck::AccessCode::parse(pin))
            static_cast<void>(core->session->login_pin().submit(std::move(*code)));
    } catch (...) {}
}

extern "C" bool session_core_sleep(session_core_t *core) {
    if (!core) return false;
    try {
        if (!core->resting) core->resting = core->session->leave(play::Leave::rest_console);
        return core->resting;
    } catch (...) { return false; }
}
