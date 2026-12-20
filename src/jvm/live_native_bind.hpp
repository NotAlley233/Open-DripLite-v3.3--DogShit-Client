#pragma once
#include <jni.h>
#include <jvmti.h>
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace opendrip::live_native {
inline std::string mangle(const std::string& text){
    std::string out;for(char c:text){if(c=='_')out+="_1";else if(c=='/')out+='_';else out+=c;}return out;
}
// Re-register only explicitly selected, exported JNI stubs in an initialized
// game class. An optional replacement vector installs the caller's wrappers
// directly; it does not recover another agent's private trampoline.
inline unsigned bind(JavaVM& vm,jvmtiEnv& ti,HMODULE module,const char* prefix,const std::vector<void*>& targets,
                     const std::vector<void*>& replacements={}){
    if(!module)throw std::runtime_error("Live native library is not loaded");
    JNIEnv* env=nullptr;if(vm.GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_8)!=JNI_OK)throw std::runtime_error("Live native binding needs attached thread");
    jint count=0;jclass* classes=nullptr;if(ti.GetLoadedClasses(&count,&classes))throw std::runtime_error("Live GetLoadedClasses failed");
    struct Classes{JNIEnv& e;jvmtiEnv& t;jint n;jclass* p;~Classes(){for(jint i=0;i<n;++i)e.DeleteLocalRef(p[i]);t.Deallocate(reinterpret_cast<unsigned char*>(p));}} owned{*env,ti,count,classes};
    unsigned bound=0;
    for(jint i=0;i<count;++i){
        char* raw=nullptr;if(ti.GetClassSignature(classes[i],&raw,nullptr))continue;
        std::string name=raw?raw:"";ti.Deallocate(reinterpret_cast<unsigned char*>(raw));
        if(name.size()<3||name[0]!='L'||name.compare(1,std::strlen(prefix),prefix))continue;
        jint status=0;if(ti.GetClassStatus(classes[i],&status)||!(status&JVMTI_CLASS_STATUS_INITIALIZED))continue;
        name=name.substr(1,name.size()-2);jint n=0;jmethodID* methods=nullptr;
        if(ti.GetClassMethods(classes[i],&n,&methods))continue;
        struct Methods{jvmtiEnv& t;jmethodID* p;~Methods(){t.Deallocate(reinterpret_cast<unsigned char*>(p));}} owned_methods{ti,methods};
        for(jint k=0;k<n;++k){jint flags=0;if(ti.GetMethodModifiers(methods[k],&flags)||(flags&0x108)!=0x108)continue;
            char* member=nullptr;char* desc=nullptr;if(ti.GetMethodName(methods[k],&member,&desc,nullptr))continue;
            const auto symbol="Java_"+mangle(name)+"_"+mangle(member);void* address=reinterpret_cast<void*>(GetProcAddress(module,symbol.c_str()));
            const auto slot=std::find(targets.begin(),targets.end(),address);
            if(address&&slot!=targets.end()){
                void* install=address;
                if(!replacements.empty()){
                    const auto index=static_cast<std::size_t>(slot-targets.begin());
                    if(index>=replacements.size()||!replacements[index])continue;
                    install=replacements[index];
                }
                JNINativeMethod entry{member,desc,install};const auto result=env->RegisterNatives(classes[i],&entry,1);
                ti.Deallocate(reinterpret_cast<unsigned char*>(member));ti.Deallocate(reinterpret_cast<unsigned char*>(desc));
                if(result!=JNI_OK||env->ExceptionCheck())throw std::runtime_error("Live RegisterNatives failed: "+symbol);
                ++bound;
            }else{ti.Deallocate(reinterpret_cast<unsigned char*>(member));ti.Deallocate(reinterpret_cast<unsigned char*>(desc));}
        }
    }
    return bound;
}
}
