#include "jvm/native_write_queue.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct Environment : JNIEnv {
    Environment(const JNINativeInterface_& interface, uintptr_t identity) : JNIEnv{&interface}, id(identity) {}
    uintptr_t id;
};

int64_t now;
bool null_reference;
jint native_result;
constexpr char hex_digits[] = "0123456789abcdef";

uintptr_t identity(JNIEnv* env) {
    return static_cast<Environment*>(env)->id;
}

int64_t clock_micros() {
    std::cout << "clock " << now << '\n';
    return now;
}

jobject JNICALL retain(JNIEnv* env, jobject descriptor) {
    const auto id = reinterpret_cast<uintptr_t>(descriptor);
    const uintptr_t global = null_reference || !id ? 0 : id + 0x4000;
    std::cout << "retain " << identity(env) << ' ' << id << ' ' << global << '\n';
    return reinterpret_cast<jobject>(global);
}

void JNICALL release(JNIEnv* env, jobject descriptor) {
    std::cout << "delete " << identity(env) << ' ' << reinterpret_cast<uintptr_t>(descriptor) << '\n';
}

jboolean JNICALL exception_check(JNIEnv*) {
    return JNI_FALSE;
}

jint JNICALL forward(JNIEnv* env, jclass type, jobject descriptor, jlong address, jint length) {
    std::cout << "write " << identity(env) << ' ' << reinterpret_cast<uintptr_t>(type) << ' '
              << reinterpret_cast<uintptr_t>(descriptor) << ' ';
    const auto* buffer = reinterpret_cast<const unsigned char*>(static_cast<uintptr_t>(address));
    if (!length) {
        std::cout << '-';
    }
    for (jint index = 0; index < length; ++index) {
        const auto byte = buffer[index];
        std::cout << hex_digits[byte >> 4] << hex_digits[byte & 15];
    }
    std::cout << '\n';
    return native_result;
}

std::vector<unsigned char> bytes(const std::string& payload) {
    std::vector<unsigned char> decoded;
    for (std::size_t index = 0; index + 1 < payload.size(); index += 2) {
        decoded.push_back(static_cast<unsigned char>(std::stoul(payload.substr(index, 2), nullptr, 16)));
    }
    return decoded;
}

}

int main() {
    using namespace opendrip;
    JNINativeInterface_ interface{};
    interface.NewGlobalRef = retain;
    interface.DeleteGlobalRef = release;
    interface.ExceptionCheck = exception_check;

    NativeWriteQueue queue;
    char command;
    uintptr_t env_id, type_id;
    std::vector<std::vector<unsigned char>> input_buffers;
    while (std::cin >> command >> env_id >> type_id) {
        Environment env(interface, env_id);
        const NativeWriteHost host{&env, reinterpret_cast<jclass>(type_id), forward};
        if (command == 'F') {
            if (!(std::cin >> native_result)) {
                queue.discard(&env);
                return 1;
            }
            queue.flush(host);
            continue;
        }
        if (command == 'D') {
            queue.discard(&env);
            input_buffers.clear();
            continue;
        }
        uintptr_t descriptor;
        int mode;
        int32_t delay;
        bool routed, flush;
        std::string payload;
        if (command != 'W' || !(std::cin >> now >> mode >> delay >> descriptor >> routed >> flush >>
                                null_reference >> native_result >> payload)) {
            queue.discard(&env);
            return 1;
        }
        if (flush) {
            queue.request_flush();
        }
        auto& buffer = input_buffers.emplace_back(bytes(payload));
        const auto address = static_cast<jlong>(reinterpret_cast<uintptr_t>(buffer.data()));
        const auto result = queue.dispatch(host, reinterpret_cast<jobject>(descriptor), address,
            static_cast<jint>(buffer.size()), routed, clock_micros, [&](jint length) {
                std::cout << "query " << length << '\n';
                return NativeWriteDelay{static_cast<NativeWriteMode>(mode), delay};
            });
        std::cout << "result " << result << '\n';
        std::fill(buffer.begin(), buffer.end(), 0xa5);
    }
    Environment env(interface, 0);
    queue.discard(&env);
    return std::cin.eof() ? 0 : 1;
}
