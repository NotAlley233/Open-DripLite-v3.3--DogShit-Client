#include "nio_socket_source.hpp"
#include <jvmti.h>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include "live_native_bind.hpp"

namespace opendrip {
namespace {
void check(jvmtiError e,const char* text){if(e!=JVMTI_ERROR_NONE)throw std::runtime_error(std::string(text)+": JVMTI "+std::to_string(e));}
struct Memory {jvmtiEnv& ti;char* value;~Memory(){if(value)ti.Deallocate(reinterpret_cast<unsigned char*>(value));}};
struct Local {JNIEnv& env;jobject value;~Local(){if(value)env.DeleteLocalRef(value);}};
}
struct JvmtiNioSocketSource::Impl final:NioSocketForwarder {
    using Scalar=jint(JNICALL*)(JNIEnv*,jclass,jobject,jlong,jint);
    using Vector=jlong(JNICALL*)(JNIEnv*,jclass,jobject,jlong,jint);
    JavaVM& vm;jvmtiEnv* ti=nullptr;jclass owner=nullptr;
    std::array<jmethodID,4> methods{};std::array<std::atomic<std::uintptr_t>,4> originals{};
    std::array<std::atomic<std::uint64_t>,4> bindings{},calls{},dispatches{};
    std::shared_ptr<NioSocketWork> work;std::atomic<bool> enabled{false},dead{false},ambiguous{false};
    std::atomic<std::uint64_t> owner_references{0};
    mutable std::mutex mutex;std::string error;
    struct Forwarding {std::array<std::atomic<std::uintptr_t>,4> targets{};std::array<std::atomic<bool>,4> module_pinned{};std::array<std::atomic<std::uint64_t>,4> entry_calls{};};
    static Forwarding forwarding;
    static std::shared_ptr<Impl> active;static thread_local unsigned depth;
    explicit Impl(JavaVM& value):vm(value){}
    ~Impl(){if(ti&&!dead)std::terminate();}
    void fail(const char* text)noexcept{enabled=false;try{std::lock_guard<std::mutex> lock(mutex);error=text;}catch(...) {}}
    void note(std::string text)noexcept{try{std::lock_guard<std::mutex> lock(mutex);error=std::move(text);}catch(...) {}}
    static unsigned index(NioSocketOperation op){return static_cast<unsigned>(op);}
    static std::uintptr_t wrapper(unsigned i){
        std::uintptr_t p=0;
        if(i==0){auto f=&read;std::memcpy(&p,&f,sizeof p);}
        else if(i==1){auto f=&write;std::memcpy(&p,&f,sizeof p);}
        else if(i==2){auto f=&readv;std::memcpy(&p,&f,sizeof p);}
        else{auto f=&writev;std::memcpy(&p,&f,sizeof p);}return p;
    }
    void publish(unsigned i,std::uintptr_t target){
        if(!target||target==wrapper(i))throw std::runtime_error("NIO forwarding target missing or recursive");
        HMODULE module=nullptr;
        // These registrations can outlive VMDeath and Agent_OnUnload. The OS
        // owns the process-lifetime pin; no FreeLibrary from DLL destruction.
        const bool pinned=GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(target),&module)!=0;
        forwarding.module_pinned[i].store(pinned,std::memory_order_release);
        forwarding.targets[i].store(target,std::memory_order_release);
        originals[i].store(target,std::memory_order_release);
    }
    std::int64_t transfer(const NioSocketCall& c)noexcept override{
        const auto i=index(c.operation);auto p=originals[i].load(std::memory_order_acquire);
        if(!p||p==wrapper(i))std::terminate();
        if(i<2){Scalar f=nullptr;std::memcpy(&f,&p,sizeof f);return f(&c.env,c.type,c.descriptor,c.address,c.count);}
        Vector f=nullptr;std::memcpy(&f,&p,sizeof f);return f(&c.env,c.type,c.descriptor,c.address,c.count);
    }
    std::int64_t callback(JNIEnv& env,jclass type,jobject fd,jlong address,jint count,NioSocketOperation op)noexcept{
        const auto i=index(op);++calls[i];++depth;struct Leave{~Leave(){--depth;}}leave;
        NioSocketCall call{env,type,fd,address,count,op};
        if(depth>1||!enabled||ambiguous||dead||env.ExceptionCheck())return transfer(call);
        auto held=std::atomic_load_explicit(&work,std::memory_order_acquire);
        if(!held||!fd||!env.IsSameObject(type,owner))return transfer(call);
        ++dispatches[i];return held->transfer(call,*this);
    }
    template<class R,NioSocketOperation Op>static R invoke(JNIEnv* e,jclass c,jobject f,jlong a,jint n)noexcept{
        forwarding.entry_calls[index(Op)].fetch_add(1,std::memory_order_relaxed);
        auto s=std::atomic_load_explicit(&active,std::memory_order_acquire);
        if(s&&!s->dead.load(std::memory_order_acquire))return static_cast<R>(s->callback(*e,c,f,a,n,Op));
        const auto i=index(Op);const auto target=forwarding.targets[i].load(std::memory_order_acquire);
        if(!target||target==wrapper(i))std::terminate();
        using Call=R(JNICALL*)(JNIEnv*,jclass,jobject,jlong,jint);Call original=nullptr;std::memcpy(&original,&target,sizeof original);
        return original(e,c,f,a,n); // no source, NioSocketCall reference or JNI access
    }
    static jint JNICALL read(JNIEnv* e,jclass c,jobject f,jlong a,jint n){return invoke<jint,NioSocketOperation::read>(e,c,f,a,n);}
    static jint JNICALL write(JNIEnv* e,jclass c,jobject f,jlong a,jint n){return invoke<jint,NioSocketOperation::write>(e,c,f,a,n);}
    static jlong JNICALL readv(JNIEnv* e,jclass c,jobject f,jlong a,jint n){return invoke<jlong,NioSocketOperation::readv>(e,c,f,a,n);}
    static jlong JNICALL writev(JNIEnv* e,jclass c,jobject f,jlong a,jint n){return invoke<jlong,NioSocketOperation::writev>(e,c,f,a,n);}
    void bind(JNIEnv& env,jmethodID candidate,void* address,void** replacement){
        jvmtiPhase phase{};check(ti->GetPhase(&phase),"NIO GetPhase");if(phase!=JVMTI_PHASE_LIVE)return;
        char *name=nullptr,*signature=nullptr;check(ti->GetMethodName(candidate,&name,&signature,nullptr),"NIO GetMethodName");Memory a{*ti,name},b{*ti,signature};
        const std::array<const char*,4> names{{"read0","write0","readv0","writev0"}};unsigned i=4;
        for(unsigned j=0;j<4;++j){if(!std::strcmp(name,names[j])){i=j;break;}}if(i==4)return;
        const char* abi=i<2?"(Ljava/io/FileDescriptor;JI)I":"(Ljava/io/FileDescriptor;JI)J";if(std::strcmp(signature,abi)){note(std::string("NIO signature ")+name+" "+signature);return;}
        jclass cls=nullptr;check(ti->GetMethodDeclaringClass(candidate,&cls),"NIO declaring class");Local cls_local{env,cls};
        char* cname=nullptr;check(ti->GetClassSignature(cls,&cname,nullptr),"NIO class signature");Memory c{*ti,cname};if(std::strcmp(cname,"Lsun/nio/ch/SocketDispatcher;")){note(std::string("NIO class ")+cname+" for "+name);return;}
        jobject loader=nullptr;check(ti->GetClassLoader(cls,&loader),"NIO class loader");Local loader_local{env,loader};if(loader)throw std::runtime_error("NIO source requires bootstrap SocketDispatcher");
        jint modifiers=0;check(ti->GetMethodModifiers(candidate,&modifiers),"NIO modifiers");if((modifiers&0x108)!=0x108||!address||!replacement||env.ExceptionCheck())throw std::runtime_error("NIO native ABI unavailable");
        std::lock_guard<std::mutex> lock(mutex);
        if(owner&&!env.IsSameObject(owner,cls)){ambiguous=true;enabled=false;error="NIO defining class changed";return;}
        if(methods[i]&&methods[i]!=candidate){ambiguous=true;enabled=false;error="NIO selected native method changed";return;}
        if(!owner){owner=static_cast<jclass>(env.NewGlobalRef(cls));owner_references=owner?1:0;if(!owner||env.ExceptionCheck())throw std::runtime_error("NIO class anchor unavailable");}
        auto target=reinterpret_cast<std::uintptr_t>(address);
        if(target==wrapper(i)){
            // Direct live registration: the wrapper itself is the installed
            // entry point, so no NativeMethodBind replacement is involved.
            if(!originals[i].load())throw std::runtime_error("NIO original target missing");
            methods[i]=candidate;++bindings[i];error.clear();return;
        }
        publish(i,target);
        // The current runtime can bind gathering I/O first. Resolve the sibling
        // scalar export only when this exact target is the same module's plain
        // JNI export; never bypass an earlier agent's native replacement.
        HMODULE module=nullptr;
        if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(address),&module)){
            const std::array<const char*,4> exports{{"Java_sun_nio_ch_SocketDispatcher_read0","Java_sun_nio_ch_SocketDispatcher_write0","Java_sun_nio_ch_SocketDispatcher_readv0","Java_sun_nio_ch_SocketDispatcher_writev0"}};
            auto current=GetProcAddress(module,exports[i]);
            if(reinterpret_cast<std::uintptr_t>(current)==target){
                for(unsigned j=0;j<4;++j){if(!originals[j].load()){auto sibling=GetProcAddress(module,exports[j]);if(sibling)publish(j,reinterpret_cast<std::uintptr_t>(sibling));}}
            }
        }
        if(!originals[i].load())throw std::runtime_error("NIO original target missing");
        methods[i]=candidate;++bindings[i];error.clear();auto proxy=wrapper(i);std::memcpy(replacement,&proxy,sizeof proxy);
    }
    static void JNICALL native_bind(jvmtiEnv*,JNIEnv* env,jthread,jmethodID method,void* address,void** replacement){
        auto s=std::atomic_load_explicit(&active,std::memory_order_acquire);if(!s||!env||s->dead)return;
        try{s->bind(*env,method,address,replacement);}catch(const std::exception& e){s->fail(e.what());}catch(...){s->fail("unknown NIO binding failure");}
    }
    static void JNICALL vm_death(jvmtiEnv*,JNIEnv* env){
        auto s=std::atomic_load_explicit(&active,std::memory_order_acquire);if(!s)return;s->enabled=false;s->dead=true;
        auto held=std::atomic_exchange(&s->work,std::shared_ptr<NioSocketWork>{});if(held&&env){held->vm_death(*env);held->release(*env);}
        if(s->owner&&env){env->DeleteGlobalRef(s->owner);s->owner=nullptr;s->owner_references=0;}
        auto old=s;std::atomic_compare_exchange_strong(&active,&old,std::shared_ptr<Impl>{});
    }
    void adopt(JNIEnv& env,jclass cls,jmethodID candidate,unsigned i){
        jobject loader=nullptr;check(ti->GetClassLoader(cls,&loader),"NIO class loader");Local loader_local{env,loader};if(loader)throw std::runtime_error("NIO source requires bootstrap SocketDispatcher");
        std::lock_guard<std::mutex> lock(mutex);
        if(owner&&!env.IsSameObject(owner,cls)){ambiguous=true;enabled=false;error="NIO defining class changed";return;}
        if(methods[i]&&methods[i]!=candidate){ambiguous=true;enabled=false;error="NIO selected native method changed";return;}
        if(!owner){owner=static_cast<jclass>(env.NewGlobalRef(cls));owner_references=owner?1:0;if(!owner||env.ExceptionCheck())throw std::runtime_error("NIO class anchor unavailable");}
        if(!methods[i]){methods[i]=candidate;++bindings[i];}
        error.clear();
    }
    // RegisterNatives to the same wrapper address does not emit a new
    // NativeMethodBind event. After a stop/start the wrappers are still
    // installed, so adopt the four methods without waiting for the event.
    void adopt_live(JNIEnv& env,jvmtiEnv& ti){
        jvmtiPhase phase{};check(ti.GetPhase(&phase),"NIO GetPhase");if(phase!=JVMTI_PHASE_LIVE)return;
        jint count=0;jclass* classes=nullptr;check(ti.GetLoadedClasses(&count,&classes),"NIO GetLoadedClasses");
        struct Classes{JNIEnv& e;jvmtiEnv& t;jint n;jclass* p;~Classes(){for(jint i=0;i<n;++i)e.DeleteLocalRef(p[i]);t.Deallocate(reinterpret_cast<unsigned char*>(p));}} owned{env,ti,count,classes};
        const std::array<const char*,4> names{{"read0","write0","readv0","writev0"}};
        for(jint i=0;i<count;++i){
            char* signature=nullptr;if(ti.GetClassSignature(classes[i],&signature,nullptr)||!signature)continue;
            const bool dispatcher=!std::strcmp(signature,"Lsun/nio/ch/SocketDispatcher;");ti.Deallocate(reinterpret_cast<unsigned char*>(signature));if(!dispatcher)continue;
            jint status=0;if(ti.GetClassStatus(classes[i],&status)||!(status&JVMTI_CLASS_STATUS_INITIALIZED))continue;
            jint n=0;jmethodID* methods=nullptr;if(ti.GetClassMethods(classes[i],&n,&methods)||!methods)continue;
            struct Methods{jvmtiEnv& t;jmethodID* p;~Methods(){t.Deallocate(reinterpret_cast<unsigned char*>(p));}} owned_methods{ti,methods};
            for(jint k=0;k<n;++k){
                jint flags=0;if(ti.GetMethodModifiers(methods[k],&flags)||(flags&0x108)!=0x108)continue;
                char* name=nullptr;char* desc=nullptr;if(ti.GetMethodName(methods[k],&name,&desc,nullptr)||!name||!desc)continue;
                unsigned index=4;for(unsigned j=0;j<4;++j){if(!std::strcmp(name,names[j])){index=j;break;}}
                const char* abi=index<2?"(Ljava/io/FileDescriptor;JI)I":"(Ljava/io/FileDescriptor;JI)J";
                const bool valid=index<4&&!std::strcmp(desc,abi);
                ti.Deallocate(reinterpret_cast<unsigned char*>(name));ti.Deallocate(reinterpret_cast<unsigned char*>(desc));
                if(!valid||!originals[index].load(std::memory_order_acquire))continue;
                adopt(env,classes[i],methods[k],index);
            }
        }
    }
    void start(const std::shared_ptr<Impl>& own,bool live=false){
        std::shared_ptr<Impl> empty;if(!std::atomic_compare_exchange_strong(&active,&empty,own))throw std::logic_error("NIO source already active");
        try{void* raw=nullptr;if(vm.GetEnv(&raw,JVMTI_VERSION_1_2)!=JNI_OK||!raw)throw std::runtime_error("NIO JVMTI unavailable");ti=static_cast<jvmtiEnv*>(raw);
            jvmtiPhase phase{};check(ti->GetPhase(&phase),"NIO GetPhase");if(phase!=(live?JVMTI_PHASE_LIVE:JVMTI_PHASE_ONLOAD))throw std::logic_error("Unexpected NIO source phase");
            jvmtiCapabilities caps{};caps.can_generate_native_method_bind_events=1;check(ti->AddCapabilities(&caps),"NIO capabilities");jvmtiEventCallbacks callbacks{};callbacks.NativeMethodBind=&native_bind;callbacks.VMDeath=&vm_death;check(ti->SetEventCallbacks(&callbacks,sizeof callbacks),"NIO callbacks");check(ti->SetEventNotificationMode(JVMTI_ENABLE,JVMTI_EVENT_VM_DEATH,nullptr),"NIO VMDeath");check(ti->SetEventNotificationMode(JVMTI_ENABLE,JVMTI_EVENT_NATIVE_METHOD_BIND,nullptr),"NIO native binds");enabled=true;
            if(live){auto module=GetModuleHandleW(L"nio.dll");const std::array<const char*,4> symbols{{"Java_sun_nio_ch_SocketDispatcher_read0","Java_sun_nio_ch_SocketDispatcher_write0","Java_sun_nio_ch_SocketDispatcher_readv0","Java_sun_nio_ch_SocketDispatcher_writev0"}};std::vector<void*> targets,proxies;bool complete=true;for(unsigned j=0;j<4;++j){auto p=module?GetProcAddress(module,symbols[j]):nullptr;if(!p){complete=false;break;}targets.push_back(reinterpret_cast<void*>(p));proxies.push_back(reinterpret_cast<void*>(wrapper(j)));publish(j,reinterpret_cast<std::uintptr_t>(p));}if(!complete||!live_native::bind(vm,*ti,module,"sun/nio/ch/SocketDispatcher;",targets,proxies))throw std::runtime_error("Running NIO natives unavailable");JNIEnv* bound=nullptr;if(vm.GetEnv(reinterpret_cast<void**>(&bound),JNI_VERSION_1_8)==JNI_OK&&bound)adopt_live(*bound,*ti);}
        }catch(...){if(ti){ti->DisposeEnvironment();ti=nullptr;}auto old=own;std::atomic_compare_exchange_strong(&active,&old,std::shared_ptr<Impl>{});throw;}
    }
};
JvmtiNioSocketSource::Impl::Forwarding JvmtiNioSocketSource::Impl::forwarding;
std::shared_ptr<JvmtiNioSocketSource::Impl> JvmtiNioSocketSource::Impl::active;
thread_local unsigned JvmtiNioSocketSource::Impl::depth=0;
JvmtiNioSocketSource::JvmtiNioSocketSource(JavaVM& vm):impl_(std::make_shared<Impl>(vm)){}
JvmtiNioSocketSource::~JvmtiNioSocketSource(){if(impl_->ti&&!impl_->dead.load())std::terminate();}
void JvmtiNioSocketSource::start_on_load(){impl_->start(impl_);}
void JvmtiNioSocketSource::start_on_attach(){impl_->start(impl_,true);}
void JvmtiNioSocketSource::set_work(std::shared_ptr<NioSocketWork> work){std::atomic_store_explicit(&impl_->work,std::move(work),std::memory_order_release);}
void JvmtiNioSocketSource::pump_work(JNIEnv& env)noexcept{auto held=std::atomic_load_explicit(&impl_->work,std::memory_order_acquire);if(held)held->pump(env,*this);}
void JvmtiNioSocketSource::release_work(JNIEnv& env)noexcept{auto held=std::atomic_exchange(&impl_->work,std::shared_ptr<NioSocketWork>{});if(held)held->release(env);}
void JvmtiNioSocketSource::request_stop()noexcept{set_work({});impl_->enabled=false;}
void JvmtiNioSocketSource::shutdown()noexcept{
    auto& s=*impl_;s.enabled=false;s.dead=true;
    auto held=std::atomic_exchange(&s.work,std::shared_ptr<NioSocketWork>{});
    if(s.ti){s.ti->DisposeEnvironment();s.ti=nullptr;}
    if(s.owner){JNIEnv* env=nullptr;if(s.vm.GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK&&env)env->DeleteGlobalRef(s.owner);}
    s.owner=nullptr;s.owner_references=0;
    auto old=s.active;std::shared_ptr<Impl> empty;
    std::atomic_compare_exchange_strong(&s.active,&old,empty);
}
std::int64_t JvmtiNioSocketSource::transfer(const NioSocketCall& call)noexcept{return impl_->transfer(call);}
bool JvmtiNioSocketSource::scalar_dispatch_available() const noexcept {
    const auto& source = *impl_;
    return source.enabled && !source.dead && !source.ambiguous && source.bindings[0] && source.bindings[1] &&
           std::atomic_load_explicit(&source.work, std::memory_order_acquire) != nullptr;
}
bool JvmtiNioSocketSource::scalar_write_available()const noexcept{return impl_->originals[1].load(std::memory_order_acquire)!=0&&!impl_->dead;}
std::int64_t JvmtiNioSocketSource::write_bytes(JNIEnv& env,jobject fd,const std::uint8_t* data,std::size_t size)noexcept{
    if(!scalar_write_available()||size>0x7fffffffU)std::terminate();
    return impl_->transfer({env,impl_->owner,fd,reinterpret_cast<jlong>(data),static_cast<jint>(size),NioSocketOperation::write});
}
NioSocketObservation JvmtiNioSocketSource::observation()const noexcept{NioSocketObservation out;for(unsigned i=0;i<4;++i){out.bindings[i]=impl_->bindings[i];out.callbacks[i]=impl_->calls[i];out.dispatched[i]=impl_->dispatches[i];out.wrapper_calls[i]=Impl::forwarding.entry_calls[i].load(std::memory_order_relaxed);out.targets[i]=impl_->originals[i];out.wrappers[i]=Impl::wrapper(i);out.forwarding_module_pinned[i]=Impl::forwarding.module_pinned[i].load(std::memory_order_acquire);}out.owner_references=impl_->owner_references;out.ambiguous=impl_->ambiguous;out.dead=impl_->dead;return out;}
std::string JvmtiNioSocketSource::last_error()const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->error;}
}
