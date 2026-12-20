#include "native_write_queue.hpp"

#include <windows.h>

#include <cstring>
#include <new>
#include <stdexcept>
#include <utility>

namespace opendrip {

jint NativeWriteQueue::dispatch(const NativeWriteHost& host, jobject descriptor, jlong address, jint length,
                                bool routed, NativeWriteClock clock,
                                const std::function<NativeWriteDelay(jint)>& query) {
    if (!routed) {
        return host.forward(host.env, host.type, descriptor, address, length);
    }
    bool closed = false;
    {
        const std::lock_guard lock(mutex_);
        closed = closed_;
    }
    if (closed) {
        // The source is stopping. Forward immediately instead of accepting
        // bytes that will have no pump or release owner.
        return host.forward(host.env, host.type, descriptor, address, length);
    }
    bool flushed = false;
    {
        const std::lock_guard lock(mutex_);
        if (flush_requested_) {
            hold_active_ = false;
            drain(host, nullptr);
            flush_requested_ = false;
            flushed = true;
        }
    }
    if (!flushed) {
        const auto delay = query(length);
        if (delay.mode != NativeWriteMode::hold) {
            const std::lock_guard lock(mutex_);
            hold_active_ = false;
            drain(host, clock);
        } else {
            const std::lock_guard lock(mutex_);
            hold_active_ = true;
        }
        const bool defer = delay.mode == NativeWriteMode::hold ||
                           (delay.mode == NativeWriteMode::timed && delay.millis != 0);
        if (!host.env->ExceptionCheck() && defer && enqueue(host.env, descriptor, address, length, delay.millis, clock)) {
            return length;
        }
        flush(host);
    }
    return host.env->ExceptionCheck() ? -1 : host.forward(host.env, host.type, descriptor, address, length);
}

void NativeWriteQueue::request_flush() {
    const std::lock_guard lock(mutex_);
    flush_requested_ = true;
}

void NativeWriteQueue::flush(const NativeWriteHost& host) {
    const std::lock_guard lock(mutex_);
    hold_active_ = false;
    if (!closed_) {
        drain(host, nullptr);
    }
}

void NativeWriteQueue::pump(const NativeWriteHost& host, NativeWriteClock clock) {
    const std::lock_guard lock(mutex_);
    if (hold_active_ || closed_) {
        return;
    }
    drain(host, clock);
}

void NativeWriteQueue::discard(JNIEnv* env) {
    const std::lock_guard lock(mutex_);
    hold_active_ = false;
    while (!pending_.empty()) {
        release_front(env);
    }
    flush_requested_ = false;
}

void NativeWriteQueue::close(JNIEnv* env) {
    const std::lock_guard lock(mutex_);
    closed_ = true;
    hold_active_ = false;
    while (!pending_.empty()) {
        release_front(env);
    }
    flush_requested_ = false;
}

bool NativeWriteQueue::enqueue(JNIEnv* env, jobject descriptor, jlong address, jint length, int32_t delay,
                               NativeWriteClock clock) {
    if (length < 0 || (length > 0 && !address)) {
        return false;
    }
    const auto deadline = delay > 0 ? clock() / 1000 + delay : -1;
    const std::lock_guard lock(mutex_);
    if (closed_) {
        return false;
    }
    PendingWrite write{env->NewGlobalRef(descriptor), length, deadline, {}};
    if (!env->ExceptionCheck()) {
        try {
            const auto size = static_cast<std::size_t>(length);
            write.data.resize(size ? size : 1);
            if (size) {
                std::memcpy(write.data.data(), reinterpret_cast<const void*>(static_cast<uintptr_t>(address)), size);
            }
            pending_.push_back(std::move(write));
            return true;
        } catch (const std::bad_alloc&) {
        } catch (const std::length_error&) {
        }
    }
    if (write.descriptor) {
        env->DeleteGlobalRef(write.descriptor);
    }
    if (!write.data.empty()) {
        SecureZeroMemory(write.data.data(), write.data.size());
    }
    return false;
}

void NativeWriteQueue::drain(const NativeWriteHost& host, NativeWriteClock clock) {
    while (!pending_.empty() && !host.env->ExceptionCheck()) {
        const auto& write = pending_.front();
        if (clock && write.deadline > 0 && clock() / 1000 < write.deadline) {
            return;
        }
        const auto address = static_cast<jlong>(reinterpret_cast<uintptr_t>(write.data.data()));
        host.forward(host.env, host.type, write.descriptor, address, write.length);
        release_front(host.env);
    }
}

void NativeWriteQueue::release_front(JNIEnv* env) {
    auto& write = pending_.front();
    if (write.descriptor) {
        env->DeleteGlobalRef(write.descriptor);
    }
    SecureZeroMemory(write.data.data(), write.data.size());
    pending_.pop_front();
}

}
