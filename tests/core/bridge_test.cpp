/* tests/core/bridge_test.cpp - drive the real adapter with Core's in-process console. */
#include "../../src/chiaki/core_bridge.cpp"
#include <libchiaking/testing/play/scripted_link.hpp>

#include <cassert>
#include <thread>

using namespace std::chrono_literals;

static void until(auto ready) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!ready()) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(1ms);
    }
}

static config_host_t host(bool ps5) {
    config_host_t result{};
    std::snprintf(result.addr, sizeof(result.addr), "192.0.2.1");
    result.is_ps5 = ps5;
    result.server_mac[0] = 2;
    result.rp_regist_key[0] = '1';
    result.rp_key[0] = 2;
    result.psn_account_id[0] = 42;
    return result;
}

static std::atomic<int> g_connected{}, g_pin{}, g_quit{}, g_rumble{}, g_audio{}, g_haptics{}, g_format{};
static std::vector<uint8_t> g_video; /* read after stop joins the worker */

static void event_received(const session_event_t *event) {
    switch (event->type) {
        case SESSION_EV_PROGRESS: assert(event->progress < 100); break;
        case SESSION_EV_CONNECTED:
            assert(event->progress == 100);
            ++g_connected;
            break;
        case SESSION_EV_LOGIN_PIN: ++g_pin; break;
        case SESSION_EV_QUIT:
            assert(!event->unreachable);
            ++g_quit;
            break;
        case SESSION_EV_RUMBLE:
            assert(event->rumble_left == 11 && event->rumble_right == 33);
            ++g_rumble;
            break;
    }
}

static bool video(const uint8_t *bytes, size_t size, int32_t lost, bool recovered) {
    assert(size == 1);
    g_video.push_back(*bytes);
    if (*bytes == 3) assert(lost == 5 && recovered);
    return g_video.size() != 1; /* the first profile header finds a full queue */
}

static bool format(uint8_t channels, uint8_t bits, uint32_t rate, uint32_t frames) {
    assert(channels == 2 && bits == 16 && rate == 48000 && frames == 480);
    ++g_format;
    return true;
}

static bool audio(const uint8_t *bytes, size_t size) {
    assert(size == 1 && *bytes == 7);
    ++g_audio;
    return true;
}

static void haptics(const uint8_t *bytes, size_t size) {
    assert(size == 4 && *bytes == 17);
    ++g_haptics;
}

static const session_core_sink_t g_sink{ event_received, video, format, audio, haptics };

static void check_settings() {
    assert(session_core_abi() == HOTARU_CORE_ABI);
    stream_settings_t stream{};
    stream.codec = CODEC_H265_HDR;
    stream.width = 1920;
    stream.height = 1080;
    stream.fps = 60;
    stream.bitrate_kbps = 17500;
    auto settings = preferences(stream);
    assert(settings && settings->picture.codec() == media::VideoCodec::h265_hdr);
    assert(settings->picture.bitrate_kbps() == 17500 && settings->sound.channels() == 2);
    stream.codec = CODEC_H265;
    assert(preferences(stream)->picture.codec() == media::VideoCodec::h265);
    stream.codec = CODEC_H264;
    assert(preferences(stream)->picture.codec() == media::VideoCodec::h264);
    auto invalid = host(true);
    invalid.via_psn = true;
    invalid.addr[0] = 0; /* PSN route */
    assert(!session_core_start(&invalid, &stream, &g_sink));
    invalid = host(true);
    invalid.server_mac[0] = 0;
    assert(!session_core_start(&invalid, &stream, &g_sink));
    invalid = host(false);
    invalid.psn_account_id[0] = 0;
    assert(!session_core_start(&invalid, &stream, &g_sink));
    stream.fps = 45;
    assert(!preferences(stream));

    using cause = play::EndReason::Cause;
    for (auto error :
         { cause::session_request_connection_refused, cause::session_request_timeout, cause::session_request_refused })
        assert(quit_event(play::Outcome::not_started(error)).unreachable);
    for (auto error :
         { cause::session_request_in_use, cause::login_pin_rejected, cause::session_request_version_mismatch })
        assert(!quit_event(play::Outcome::not_started(error)).unreachable);
    session_core ps4(g_sink);
    auto paired = host(false);
    paired.via_psn = true; /* still a LAN route when the app supplies the address */
    assert(ps4.prepare(paired));
    assert(ps4.console->generation() == consoles::Generation::ps4);
    assert(ps4.player->account_id() == ck::AccountId{ 42 });
}

static void check_controller(session_core_t *core, play::testing::ScriptedLink &link) {
    link.ask_for_login_pin(false);
    until([] { return g_pin == 1; });
    session_core_pin(core, "123");
    session_core_pin(core, "0123");
    until([&] { return link.login_pin().view() == "0123"; });
    assert(link.count("login_pin") == 1);
    session_pad_t input{};
    input.buttons = SESSION_PAD_BTN_CIRCLE | SESSION_PAD_BTN_PS | (1u << 28);
    input.l2 = 21;
    input.r2 = 191;
    input.left_x = -32768;
    input.right_y = 32767;
    input.touch_down = true;
    input.touch_x = 119;
    input.touch_y = 27;
    input.motion = true;
    input.gyro_z = 0.5f;
    input.accel_y = 1;
    session_core_pad(core, &input);
    input = {};
    session_core_pad(core, &input);
    const auto first = pad::SeatNumber::first();
    until([&] { return link.controller_samples(first).size() >= 2; });
    const auto samples = link.controller_samples(first);
    const auto &down = samples.front();
    assert(down.buttons ==
           (std::to_underlying(pad::ControllerButton::moon) | std::to_underlying(pad::ControllerButton::ps)));
    assert(down.left_x == -32768 && down.right_y == 32767 && down.l2 == 21 && down.r2 == 191);
    assert(down.touches[0].id == 0 && down.touches[0].x == 119 && down.touches[0].y == 27);
    assert(down.gyro_z == 0.5f && down.accel_y == 1);
    assert(samples.back().touches[0].id == -1 && samples.back().gyro_z == 0 && !samples.back().buttons);
}

static void check_stream(play::testing::ScriptedLink &link) {
    media::StreamDescription description;
    description.profiles.push_back({ 1280, 720, { std::byte{ 1 } } });
    description.profiles.push_back({ 1920, 1080, { std::byte{ 9 } } });
    description.audio = { 2, 16, 48000, 480 };
    link.describe(description);
    link.show(media::VideoFrame({ .bytes = { std::byte{ 2 } }, .frame_index = 1 }));
    until([&] { return link.count("video_loss") && link.keyframe_requests(); });
    const auto requests = link.keyframe_requests();
    link.show(
        media::VideoFrame({ .bytes = { std::byte{ 3 } }, .frame_index = 2, .frames_lost = 5, .recovered = true }));
    link.block_picture(true);
    link.show(media::VideoFrame({ .bytes = { std::byte{ 4 } }, .frame_index = 3 }));
    link.block_picture(false);
    until([&] { return link.keyframe_requests() > requests; });
    link.show(media::VideoFrame(
        { .bytes = { std::byte{ 9 } }, .frame_index = 4, .adaptive_stream_index = 1, .profile_header = true }));
    link.show(media::VideoFrame({ .bytes = { std::byte{ 5 } }, .frame_index = 5, .adaptive_stream_index = 1 }));
    link.sound(media::AudioUnit{ .bytes = { std::byte{ 8 } }, .voice = true });
    link.sound(media::AudioUnit{ .bytes = { std::byte{ 8 } }, .controller_speaker = 0 });
    link.sound(media::AudioUnit{ .bytes = { std::byte{ 8 } }, .raw_pcm = true });
    link.sound(media::AudioUnit{ .bytes = { std::byte{ 7 } } });
    link.feed_back({ *pad::SeatNumber::create(1), pad::Rumble{ 99, 99 } });
    link.feed_back({ pad::SeatNumber::first(), pad::Rumble{ 11, 33 } });
    const std::byte pcm[4]{ std::byte{ 17 } };
    link.feed_back({ pad::SeatNumber::first(), pad::HapticAudio{ pcm } });
    until([] { return g_haptics == 1 && g_rumble == 1 && g_audio == 1; });
}

static auto start_scripted(play::testing::ScriptedLink &link) {
    auto core = std::make_unique<session_core>(g_sink);
    assert(core->prepare(host(true)));
    assert(core->console->generation() == consoles::Generation::ps5);
    auto started = core->core->play().start_scripted(core->player, play::Where::home, link, {}, *core, *core);
    assert(started);
    core->attach(std::move(*started));
    return core;
}

/* Match Core's queue slots. Defining aligned new is insufficient if the
 * target's std::allocator still silently uses ordinary malloc. */
static void check_queue_alignment() {
    struct alignas(64) Slot { std::byte bytes[64]; };
    std::allocator<Slot> allocator;
    constexpr size_t count = 8193;
    auto *slots = allocator.allocate(count);
    assert(reinterpret_cast<uintptr_t>(slots) % alignof(Slot) == 0);
    allocator.deallocate(slots, count);
}

int main() {
    check_queue_alignment();
    check_settings();
    ck::platform::DefaultPlatform platform;
    play::testing::ScriptedLink link{ platform.threading(), platform.clock() };
    auto core = start_scripted(link);
    link.connect();
    until([] { return g_connected == 1; });
    check_controller(core.get(), link);
    check_stream(link);
    assert(session_core_sleep(core.get()));
    session_core_stop(core.release());
    assert(g_quit == 1 && link.count("rest") == 1);
    assert(g_format == 1);
    assert((g_video == std::vector<uint8_t>{ 1, 1, 3, 9, 5 }));
    /* A cancelled attempt can finish before the first connected event. No callbacks cross into a later session. */
    play::testing::ScriptedLink cancelled{ platform.threading(), platform.clock() };
    session_core_stop(start_scripted(cancelled).release());
    assert(g_quit == 2 && g_connected == 1 && cancelled.count("rest") == 0);
    std::puts("Core LAN bridge passed");
}
