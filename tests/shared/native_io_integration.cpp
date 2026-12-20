#include "jvm/native_read_dispatch.hpp"
#include "jvm/native_write_queue.hpp"
#include "jvm/nio_thread_filter.hpp"
#include "modules/shared/native_io_query.hpp"

#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace opendrip;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

int64_t now = 1'000'000;
int clock_reads = 0;

int64_t clock_micros() {
    ++clock_reads;
    return now;
}

struct Fixture;

struct Environment : JNIEnv {
    Fixture& fixture;
    int identity;
    bool pending_exception = false;
    Environment(const JNINativeInterface_* table, Fixture& owner, int id)
        : JNIEnv{table}, fixture(owner), identity(id) {}
};

struct Write {
    int env;
    uintptr_t type;
    uintptr_t descriptor;
    std::string payload;
};

struct Fixture {
    JNINativeInterface_ table{};
    Environment first{&table, *this, 1}, second{&table, *this, 2};
    NativeReadDispatch reader;
    NativeWriteQueue writer;
    NativeReadGate gate;
    NativeReadGatePolicy gate_policy{100, 0, 7};
    PositionTrailCapture trail;
    WriteDelayState range;
    NativeIoQuery query;
    std::map<uintptr_t, uintptr_t> references;
    std::vector<Write> writes;
    std::vector<int> releases;
    std::vector<uint32_t> socket_modes;
    uintptr_t next_reference = 0x4000;
    int queries = 0;
    int gate_queries = 0;
    int trail_queries = 0;
    int forwarded_reads = 0;

    Fixture() {
        table.ExceptionCheck = [](JNIEnv* env) -> jboolean {
            return static_cast<Environment*>(env)->pending_exception ? JNI_TRUE : JNI_FALSE;
        };
        table.NewGlobalRef = [](JNIEnv* env, jobject descriptor) -> jobject {
            auto& f = static_cast<Environment*>(env)->fixture;
            const auto ref = f.next_reference++;
            f.references.emplace(ref, reinterpret_cast<uintptr_t>(descriptor));
            return reinterpret_cast<jobject>(ref);
        };
        table.DeleteGlobalRef = [](JNIEnv* env, jobject descriptor) {
            auto& e = *static_cast<Environment*>(env);
            require(e.fixture.references.erase(reinterpret_cast<uintptr_t>(descriptor)) == 1,
                    "global reference released more than once");
            e.fixture.releases.push_back(e.identity);
        };
        query.read_gate = &gate;
        query.trail = &trail;
        query.range = &range;
        query.input_allowed = true;
        query.hold_trail_reads = true;
        query.trail_settings.activation_key = 0x87;
        query.trail_settings.mode = 1;
        query.trail_delay_millis = 7;
        query.range_delay_millis = 13;
    }

    ~Fixture() { writer.discard(&second); }

    static jint JNICALL forward(JNIEnv* env, jclass type, jobject descriptor, jlong address, jint length) {
        auto& e = *static_cast<Environment*>(env);
        const auto ref = reinterpret_cast<uintptr_t>(descriptor);
        const auto found = e.fixture.references.find(ref);
        const auto original = found == e.fixture.references.end() ? ref : found->second;
        const auto* bytes = reinterpret_cast<const char*>(static_cast<uintptr_t>(address));
        e.fixture.writes.push_back({e.identity, reinterpret_cast<uintptr_t>(type), original,
                                   length ? std::string(bytes, static_cast<size_t>(length)) : std::string{}});
        return -19;
    }

    NativeWriteHost host(Environment& env) { return {&env, reinterpret_cast<jclass>(0x80 + env.identity), forward}; }

    jint write(uintptr_t descriptor, std::string payload, Environment& env, bool routed = true) {
        const auto result = writer.dispatch(host(env), reinterpret_cast<jobject>(descriptor),
            static_cast<jlong>(reinterpret_cast<uintptr_t>(payload.data())), static_cast<jint>(payload.size()),
            routed, clock_micros, [&](jint) {
                ++queries;
                return query.write_delay(clock_micros);
            });
        // Every deferred write must own a copy after its caller changes the buffer.
        std::fill(payload.begin(), payload.end(), '?');
        return result;
    }

    int read(bool routed = true, bool context = true) {
        const NativeReadRoute route{routed, context, L"fixture io", L"fixture", L"io"};
        NativeReadCallbacks callbacks;
        callbacks.forward = [&] { ++forwarded_reads; return -23; };
        callbacks.read_descriptor = [] { return -17; };
        callbacks.set_socket_mode = [&](int64_t socket, uint32_t& mode) -> std::optional<int32_t> {
            require(socket == -17, "descriptor was not sign extended");
            socket_modes.push_back(mode);
            return 0;
        };
        callbacks.query_read_gate = [&] {
            ++gate_queries;
            return query.read_gate && query.read_gate->query(query.input_allowed);
        };
        callbacks.query_trail = [&] {
            ++trail_queries;
            return query.trail && query.trail->query_read(query.trail_settings, query.input_allowed,
                                                         query.hold_trail_reads);
        };
        return reader.dispatch(route, callbacks);
    }

    void gate_active() {
        NativeReadGateFrame frame;
        frame.ready = true;
        frame.frame_millis = 1000;
        frame.candidates.push_back({5, {0, 0, 2}});
        gate.stage2(gate_policy, frame);
        frame.frame_millis = 1001;
        frame.candidates[0].position[2] = 5;
        gate.stage2(gate_policy, frame);
        require(gate.snapshot().active, "stage 2 did not activate Backtrack");
    }

    void trail_frame(bool ready = true, bool nearby = true) {
        PositionTrailCaptureFrame frame;
        frame.ready = ready;
        frame.position = [] { return PositionTrailPoint{0, 0, 0}; };
        frame.counter = [](PositionTrailCounter) { return 0; };
        trail.stage6(query.trail_settings, frame, clock_micros, [] { return 0.0; },
                     [nearby] { return nearby; });
    }

    void trail_active() {
        trail.handle_key(query.trail_settings, 0x87, false, true);
        trail_frame();
        require(trail.active(), "stage 6 did not activate Fake Lag");
    }

    void range_frame(int hurt = 0) {
        WriteDelayFrame frame;
        frame.ready = true;
        frame.player_age = 100;
        frame.player_hurt_time = hurt;
        frame.timestamp_millis = 1000;
        frame.candidates.push_back({5, {0, 0, 5}, true});
        range.stage2(frame, false, [] { return 0.0; });
    }
};

void check_reads() {
    Fixture f;
    f.gate_active();
    f.trail_active();
    require(f.query.read_held() && f.read() == 0, "Backtrack did not hold read");
    require(f.gate_queries == 1 && f.trail_queries == 0, "read queries did not short circuit");
    require(f.socket_modes == std::vector<uint32_t>{0, 1}, "socket preparation order");
    f.gate.stage3(f.gate_policy, 1101);
    require(f.read() == 0 && f.trail_queries == 0, "hold duration boundary");
    f.gate.stage3(f.gate_policy, 1102);
    require(!f.gate.snapshot().active && f.query.read_held() && f.read() == 0 && f.trail_queries == 1,
            "expired Backtrack did not fall through to Fake Lag");
    require(f.socket_modes.size() == 2, "known socket reconfigured");
    f.query.input_allowed = false;
    require(!f.query.read_held() && f.read() == -23, "input permission did not forward read");
    f.query.input_allowed = true;
    require(f.read(false) == -23 && f.read(true, false) == -23, "host routing gate did not forward read");
    f.query.hold_trail_reads = false;
    require(!f.query.read_held() && f.read() == -23, "mode 1 ignored host hold flag");
    f.query.trail_settings.mode = 4;
    require(f.query.read_held() && f.read() == 0, "mode 4 did not hold read independently");
    f.reader.reset_sockets([&](int64_t socket, uint32_t& mode) -> std::optional<int32_t> {
        require(socket == -17 && mode == 0, "socket stop restoration");
        f.socket_modes.push_back(mode);
        return 0;
    });
    f.reader.reset_sockets([&](int64_t, uint32_t&) -> std::optional<int32_t> {
        throw std::runtime_error("socket restored twice");
    });
    require(f.socket_modes == std::vector<uint32_t>{0, 1, 0}, "socket lifecycle");
}

void check_trail_nearby() {
    Fixture f;
    f.query.trail_settings.mode = 3;
    f.query.trail_settings.test_nearby_override = false;
    f.trail_frame(true, false);
    require(!f.trail.active(), "mode 3 started without a nearby player");
    f.trail_frame(true, false);
    require(!f.trail.active(), "mode 3 ignored the nearby-player result");
    f.query.trail_settings.test_nearby_override = true;
    f.trail_frame(true, false);
    require(f.trail.active(), "mode 3 nearby override did not start");
}

void check_thread_filter() {
    using SetThreadDescriptionFn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    const auto set_description = reinterpret_cast<SetThreadDescriptionFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    const std::wstring filter = L"opendrip-io";
    require(!nio_thread_eligible(filter, std::nullopt), "failed description query did not forward");
    require(!nio_thread_eligible(filter, std::wstring{}), "empty description did not forward");
    require(!nio_thread_eligible(filter, std::wstring(L"Render thread")),
            "mismatched description did not forward");
    require(nio_thread_eligible(filter, std::wstring(L"opendrip-io")), "exact description did not match");
    require(nio_thread_eligible(filter, std::wstring(L"Game opendrip-io worker")),
            "partial description did not match");
    require(!nio_thread_eligible(L"", std::wstring(L"opendrip-io")), "empty filter held a routed call");
    if (!set_description) {
        std::cout << "thread description API unavailable; decision table only\n";
        return;
    }
    // Real Win32 round-trip: production queries the OS description, not a mock.
    require(SUCCEEDED(set_description(GetCurrentThread(), L"opendrip-native-test")),
            "could not set thread description");
    const auto description = current_nio_thread_description();
    require(description && *description == L"opendrip-native-test", "thread description query");
    require(nio_thread_eligible(L"native-test", description), "queried description did not match");
    require(SUCCEEDED(set_description(GetCurrentThread(), L"")), "could not clear thread description");
    const auto cleared = current_nio_thread_description();
    require(cleared && cleared->empty(), "cleared description not returned empty");
    require(!nio_thread_eligible(L"native-test", cleared), "cleared description matched filter");
}

void check_stop_race() {
    Fixture f;
    bool closed_during_query = false;
    const NativeWriteHost host{&f.second, reinterpret_cast<jclass>(0x1), &Fixture::forward};
    char bytes[8]{};
    const auto result = f.writer.dispatch(
        host, reinterpret_cast<jobject>(0x77), reinterpret_cast<jlong>(bytes), 8, true, &clock_micros,
        [&](jint) {
            f.writer.close(&f.second);
            closed_during_query = true;
            return NativeWriteDelay{NativeWriteMode::hold, 0};
        });
    require(closed_during_query, "stop race did not close the queue");
    // The fixture forward returns -19; the write must reach the host directly
    // because close() released the queue while the delay query was running.
    require(result == -19, "stopped queue did not forward the accepted write");
    require(f.references.empty(), "stopped queue leaked a global reference");
    require(f.writes.size() == 1 && f.writes[0].payload.size() == 8,
            "stopped queue did not forward exactly one write");
}

void check_close_and_restart() {
    Fixture f;
    now = 3'000'000;
    f.range_frame();
    require(f.write(41, "queued", f.first) == 6 && f.references.size() == 1, "close setup");
    f.writer.close(&f.second);
    require(f.references.empty() && f.writes.empty(), "close forwarded queued bytes or leaked a reference");
    // Every call after close forwards directly: no queue owner, no pump.
    require(f.write(42, "closed", f.second) == -19 && f.writes.size() == 1 &&
            f.writes[0].payload == "closed", "closed queue did not forward directly");
    f.writer.pump(f.host(f.second), &clock_micros);
    f.writer.request_flush();
    f.writer.pump(f.host(f.second), &clock_micros);
    require(f.writes.size() == 1 && f.references.empty(), "closed queue still accepted or drained writes");
    // A restart allocates a fresh worker and queue, matching the runtime's
    // per-start make_nio_socket_work().
    NativeWriteQueue restarted;
    char bytes[8]{};
    const auto accepted = restarted.dispatch(
        f.host(f.second), reinterpret_cast<jobject>(0x88), reinterpret_cast<jlong>(bytes), 8, true,
        &clock_micros, [](jint) { return NativeWriteDelay{NativeWriteMode::timed, 40}; });
    require(accepted == 8 && f.references.size() == 1 && f.writes.size() == 1,
            "restart did not accept a delayed write");
    restarted.discard(&f.second);
    require(f.references.empty() && f.writes.size() == 1, "restart discard forwarded or leaked");
}

void check_cross_thread_close() {
    Fixture f;
    now = 4'000'000;
    f.range_frame();
    std::mutex gate_mutex;
    std::condition_variable gate;
    bool query_entered = false;
    bool closed = false;
    jint result = 0;
    bool completed = false;
    std::thread writer([&] {
        const NativeWriteHost host{&f.second, reinterpret_cast<jclass>(0x1), &Fixture::forward};
        char bytes[8]{};
        result = f.writer.dispatch(
            host, reinterpret_cast<jobject>(0x99), reinterpret_cast<jlong>(bytes), 8, true, &clock_micros,
            [&](jint) {
                std::unique_lock lock(gate_mutex);
                query_entered = true;
                gate.notify_all();
                gate.wait(lock, [&] { return closed; });
                return NativeWriteDelay{NativeWriteMode::hold, 0};
            });
        completed = true;
    });
    {
        // Holder thread is paused inside the delay query, outside the queue
        // mutex. Close from this thread and let the writer continue.
        std::unique_lock lock(gate_mutex);
        gate.wait(lock, [&] { return query_entered; });
        f.writer.close(&f.second);
        closed = true;
    }
    gate.notify_all();
    writer.join();
    require(completed, "cross-thread close did not finish the writer");
    require(result == -19, "cross-thread close did not forward the write");
    require(f.references.empty(), "cross-thread close leaked a global reference");
    require(f.writes.size() == 1 && f.writes[0].payload.size() == 8,
            "cross-thread close forwarded the wrong number of writes");
}

void check_write_order_and_stop() {
    Fixture f;
    now = 1'000'000;
    f.range_frame();
    require(f.range.snapshot().mode == WriteDelayMode::full, "stage 2 did not activate Lag Range");
    require(f.write(11, "first", f.first) == 5 && f.references.size() == 1, "timed enqueue");
    // A later zero-deadline write cannot pass a future timed queue head.
    now = 1'005'000;
    f.trail_active();
    f.query.trail_delay_millis = -13;
    const auto delay = f.query.write_delay(clock_micros);
    require(delay.mode == NativeWriteMode::hold && delay.millis == 0, "combined hold and delay");
    require(f.write(12, "second", f.first) == 6 && f.writes.empty(), "hold drained earlier writes");
    f.trail.handle_key(f.query.trail_settings, 0x87, true, false);
    f.trail_frame();
    f.query.trail_delay_millis = 7;
    now = 1'019'999;
    require(f.write(13, "third", f.second) == 5 && f.writes.empty(), "FIFO head did not block later write");
    now = 1'020'000;
    require(f.write(14, "fourth", f.second) == 6 && f.writes.size() == 2, "equal deadline did not drain");
    require(f.writes[0].descriptor == 11 && f.writes[0].payload == "first" &&
            f.writes[1].descriptor == 12 && f.writes[1].payload == "second", "copied FIFO payloads");
    require(f.writes[0].env == 2 && f.writes[0].type == 0x82 && f.releases == std::vector<int>{2, 2},
            "queued write used enqueue thread environment");
    const auto before_queries = f.queries;
    require(f.write(15, "unrouted", f.second, false) == -19 && f.queries == before_queries,
            "unrouted write queried modules");
    f.writer.request_flush();
    require(f.write(16, "flush", f.second) == -19 && f.queries == before_queries,
            "requested flush queried modules or lost host result");
    require(f.writes.size() == 6 && f.writes[3].descriptor == 13 && f.writes[4].descriptor == 14 &&
            f.writes[5].descriptor == 16 && f.references.empty(), "requested flush order or reference leak");
    require(f.write(17, "discard", f.first) == 7, "stop setup");
    const auto before_stop = f.writes.size();
    f.writer.discard(&f.second);
    f.writer.discard(&f.second);
    require(f.references.empty() && f.writes.size() == before_stop, "stop forwarded pending write");
    // The owner supplies an attached environment for stop; no new query occurs after stop.
    require(f.releases.back() == 2 && f.releases.size() == 5, "stop did not release once on caller thread");
}

void check_release_override() {
    Fixture f;
    now = 2'000'000;
    f.trail_active();
    f.range_frame();
    require(f.write(21, "held", f.first) == 4 && f.writes.empty(), "hold setup");
    f.range_frame(9);
    require(f.range.snapshot().release_countdown == 5, "damage did not release Lag Range");
    const auto before_queries = f.queries;
    f.writer.request_flush();
    require(f.write(22, "flush", f.second) == -19 && f.queries == before_queries &&
            f.range.snapshot().release_countdown == 5, "flush consumed release counter");
    for (int left = 4; left >= 0; --left) {
        require(f.write(23, "pass", f.second) == -19 && f.range.snapshot().release_countdown == left,
                "later module pass did not override Fake Lag hold exactly once");
    }
    require(f.write(24, "held again", f.second) == 10 && f.references.size() == 1,
            "hold did not resume after release countdown");
    f.query.input_allowed = false;
    require(f.write(25, "blocked input", f.second) == -19 && f.references.empty(),
            "input denial did not flush held write and forward current");
}

void check_overflow_and_exception() {
    Fixture f;
    f.range_frame();
    f.query.trail_delay_millis = std::numeric_limits<int32_t>::max();
    f.query.range_delay_millis = 1;
    const auto combined = f.query.write_delay(clock_micros);
    require(combined.mode == NativeWriteMode::timed && combined.millis == std::numeric_limits<int32_t>::min(),
            "signed delay did not wrap");
    const auto before_clock = clock_reads;
    require(f.write(31, "wrapped", f.first) == 7 && clock_reads == before_clock,
            "nonpositive deadline read clock");
    f.second.pending_exception = true;
    f.query.trail_delay_millis = f.query.range_delay_millis = 0;
    require(f.write(32, "exception", f.second) == -1 && f.writes.empty() && f.references.size() == 1,
            "pending JNI exception lost queued reference or forwarded");
    f.second.pending_exception = false;
    require(f.write(33, "recovered", f.second) == -19 && f.writes.size() == 2 && f.references.empty(),
            "exception recovery did not flush FIFO and forward");
}

}

int main() {
    try {
        check_reads();
        check_trail_nearby();
        check_thread_filter();
        check_stop_race();
        check_close_and_restart();
        check_cross_thread_close();
        check_write_order_and_stop();
        check_release_override();
        check_overflow_and_exception();
        std::cout << "native I/O integration: read routing, thread filter, FIFO deadlines, module overrides, "
                     "stop, restart and JNI recovery passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
