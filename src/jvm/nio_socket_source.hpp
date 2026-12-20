#pragma once
#include <jni.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace opendrip {
enum class NioSocketOperation:unsigned {read,write,readv,writev};
struct NioSocketCall {
    JNIEnv& env;jclass type;jobject descriptor;jlong address;jint count;
    NioSocketOperation operation;
};
class NioSocketForwarder {
public:
    virtual ~NioSocketForwarder()=default;
    virtual std::int64_t transfer(const NioSocketCall&)noexcept=0;
};
class NioSocketWork {
public:
    virtual ~NioSocketWork()=default;
    // Must preserve the JNI exception/return contract. A work item owns any
    // accepted delayed bytes and cannot throw then retry the original call.
    virtual std::int64_t transfer(const NioSocketCall&,NioSocketForwarder&)noexcept=0;
    virtual void vm_death(JNIEnv&)noexcept{}
    // Called once per game frame on an attached thread to release due writes.
    virtual void pump(JNIEnv&,NioSocketForwarder&)noexcept{}
    // Runs on an attached thread before the source drops its work pointer.
    virtual void release(JNIEnv&)noexcept{}
};
struct NioSocketObservation {
    std::array<std::uint64_t,4> bindings{},callbacks{},dispatched{},wrapper_calls{};
    std::array<std::uintptr_t,4> targets{};
    std::array<std::uintptr_t,4> wrappers{}; // diagnostics, not code leases
    std::array<bool,4> forwarding_module_pinned{};
    std::uint64_t owner_references=0;
    bool ambiguous=false,dead=false;
};
// Ordinary bootstrap SocketDispatcher ABI only. Captures both scalar and
// gathering I/O without rewriting instructions or exposing a global packet
// fiction. Work may select one actual FileDescriptor by Java object identity.
// Source/work survive through VMDeath; this DLL remains loaded until JVM exit.
// Registered JNI tails use independent typed targets after source destruction,
// without JNI/work access. Module-backed targets are pinned through process
// exit; static destruction never calls FreeLibrary. Private provider code still
// requires its own lifetime guarantee; hot unload is unsupported.
// set_work(nullptr) is only valid after the
// owner's accepted buffers have been delivered or the connection has closed.
// start_on_attach re-registers the initialized bootstrap SocketDispatcher's
// ordinary nio.dll exports. Earlier private agent replacements are not retained.
class JvmtiNioSocketSource final:public NioSocketForwarder {
public:
    explicit JvmtiNioSocketSource(JavaVM&);
    ~JvmtiNioSocketSource();
    void start_on_load();
    void start_on_attach();
    void set_work(std::shared_ptr<NioSocketWork>);
    void pump_work(JNIEnv&)noexcept;
    void release_work(JNIEnv&)noexcept;
    void request_stop()noexcept;
    void shutdown()noexcept;
    std::int64_t transfer(const NioSocketCall&)noexcept override;
    bool scalar_dispatch_available() const noexcept;
    bool scalar_write_available()const noexcept;
    std::int64_t write_bytes(JNIEnv&,jobject descriptor,const std::uint8_t*,std::size_t)noexcept;
    NioSocketObservation observation()const noexcept;
    std::string last_error()const;
private:struct Impl;std::shared_ptr<Impl> impl_;
};
}
