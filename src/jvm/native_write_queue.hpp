#pragma once

#include "../modules/shared/native_write_delay.hpp"

#include <jni.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace opendrip {

using NativeWriteForward = jint(JNICALL*)(JNIEnv*, jclass, jobject, jlong, jint);
using NativeWriteClock = int64_t (*)();

struct NativeWriteHost {
    JNIEnv* env;
    jclass type;
    NativeWriteForward forward;
};

class NativeWriteQueue {
public:
    // Calls query only after the caller's routing gate and the pending flush check.
    jint dispatch(const NativeWriteHost& host, jobject descriptor, jlong address, jint length,
                  bool routed, NativeWriteClock clock, const std::function<NativeWriteDelay(jint)>& query);
    void request_flush();
    void flush(const NativeWriteHost& host);
    // Sends only entries whose deadline has elapsed; call once per game frame.
    void pump(const NativeWriteHost& host, NativeWriteClock clock);
    // Release remaining references on the attached host thread before destroying the queue.
    void discard(JNIEnv* env);
    // Stop accepting delayed writes, then release queued references. A writer
    // already past its routing query cannot enqueue after this returns.
    void close(JNIEnv* env);

private:
    struct PendingWrite {
        jobject descriptor;
        jint length;
        int64_t deadline;
        std::vector<unsigned char> data;
    };

    bool enqueue(JNIEnv* env, jobject descriptor, jlong address, jint length, int32_t delay, NativeWriteClock clock);
    void drain(const NativeWriteHost& host, NativeWriteClock clock);
    void release_front(JNIEnv* env);

    std::mutex mutex_;
    std::deque<PendingWrite> pending_;
    bool closed_ = false;
    bool flush_requested_ = false;
    // Hold mode keeps accepted prefixes queued even when the frame pump runs.
    bool hold_active_ = false;
};

}
