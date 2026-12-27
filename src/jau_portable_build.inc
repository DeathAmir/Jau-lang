namespace portable_driver {
struct Temp {
    fs::path dir;
    Temp(){
        std::random_device rng;auto root=fs::temp_directory_path();
        for(int i=0;i<32;++i){auto candidate=root/("jauc-aot-"+std::to_string(rng())+"-"+std::to_string(rng()));std::error_code ec;if(fs::create_directory(candidate,ec)){dir=candidate;return;}}
        throw Error("cannot create private AOT build directory");
    }
    ~Temp(){std::error_code ec;if(!dir.empty())fs::remove_all(dir,ec);}
};
static int run(const std::vector<std::string>&args){
    if(args.empty())throw Error("empty compiler command");
#ifdef _WIN32
    auto quote=[](const std::string& value){std::string q="\"";size_t slashes=0;for(char c:value){if(c=='\\'){++slashes;continue;}if(c=='"'){q.append(slashes*2+1,'\\');q+='"';}else{q.append(slashes,'\\');q+=c;}slashes=0;}q.append(slashes*2,'\\');return q+"\"";};
    std::string command;for(auto&a:args){if(!command.empty())command+=" ";command+=quote(a);}
    STARTUPINFOA si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessA(nullptr,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))throw Error("cannot start compiler: "+args[0]);
    WaitForSingleObject(pi.hProcess,INFINITE);DWORD rc=1;GetExitCodeProcess(pi.hProcess,&rc);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return (int)rc;
#else
    std::vector<char*> raw;for(auto& a:args)raw.push_back(const_cast<char*>(a.c_str()));raw.push_back(nullptr);
    auto pid=fork();if(pid<0)throw Error("cannot fork compiler");
    if(pid==0){execvp(raw[0],raw.data());_exit(127);}
    int status=0;while(waitpid(pid,&status,0)<0){if(errno!=EINTR)throw Error("cannot wait for compiler");}
    return WIFEXITED(status)?WEXITSTATUS(status):1;
#endif
}
static std::string env(const char* key){const char*p=std::getenv(key);return p?p:"";}
struct Toolchain {std::string cxx,ar;std::vector<std::string> flags;bool android=false,windows=false;};
static Toolchain toolchain(const std::string&target,const CompileOptions&o){
    Toolchain result;result.android=target.rfind("android-",0)==0;result.windows=target.rfind("windows-",0)==0;
    if(result.android){
        static const std::unordered_map<std::string,std::string> triples={
            {"android-armv7","armv7a-linux-androideabi"},{"android-armeabi-v7a","armv7a-linux-androideabi"},
            {"android-arm64","aarch64-linux-android"},{"android-arm64-v8a","aarch64-linux-android"},
            {"android-x86","i686-linux-android"},{"android-x86_64","x86_64-linux-android"}
        };
        auto it=triples.find(target);if(it==triples.end())throw Error("unsupported Android ABI: "+target);
        if(o.android_api<21||o.android_api>10000)throw Error("Android API must be >=21");
        std::string ndk=o.ndk_path.empty()?env("ANDROID_NDK_HOME"):o.ndk_path;
        if(ndk.empty())ndk=env("ANDROID_NDK_ROOT");if(ndk.empty())throw Error("Android NDK required: use --ndk PATH or ANDROID_NDK_HOME");
#ifdef _WIN32
        const char* host="windows-x86_64";const char* suffix=".exe";
#elif defined(__APPLE__)
        const char* host="darwin-x86_64";const char* suffix="";
#else
        const char* host="linux-x86_64";const char* suffix="";
#endif
        fs::path bin=fs::path(ndk)/"toolchains"/"llvm"/"prebuilt"/host/"bin";
        result.cxx=(bin/(std::string("clang++")+suffix)).string();result.ar=(bin/(std::string("llvm-ar")+suffix)).string();
        if(!fs::is_regular_file(result.cxx))throw Error("NDK clang++ not found: "+result.cxx);
        result.flags.push_back("--target="+it->second+std::to_string(o.android_api));
    }else if(target=="linux-x86_64"||target=="linux-x86"){
#ifndef _WIN32
        result.cxx=env("JAU_PORTABLE_CXX");if(result.cxx.empty())result.cxx="c++";
        result.ar="ar";result.flags.push_back(target=="linux-x86"?"-m32":"-m64");
#else
        result.cxx=env("JAU_PORTABLE_CXX");if(result.cxx.empty())throw Error("Linux cross toolchain required via JAU_PORTABLE_CXX");
        result.ar="llvm-ar";result.flags.push_back(target=="linux-x86"?"-m32":"-m64");
#endif
    }else if(target=="windows-x86_64"||target=="windows-x86"){
        result.cxx=env("JAU_PORTABLE_CXX");result.ar="llvm-ar";
#ifdef _WIN32
        if(result.cxx.empty())result.cxx="clang++";
        result.flags.push_back(target=="windows-x86"?"--target=i686-pc-windows-msvc":"--target=x86_64-pc-windows-msvc");
#else
        if(result.cxx.empty())result.cxx=target=="windows-x86"?"i686-w64-mingw32-g++":"x86_64-w64-mingw32-g++";
        result.ar=target=="windows-x86"?"i686-w64-mingw32-ar":"x86_64-w64-mingw32-ar";
#endif
    }else throw Error("unknown portable AOT target: "+target);
    return result;
}
} // namespace portable_driver

Result portable_build(const std::string&input,const std::string&output,const std::string&target,const std::string&kind,const CompileOptions&o,bool from_ir){
    try{
        if(o.optimize<0||o.optimize>3)throw Error("invalid optimization level");
        if(kind!="native"&&kind!="obj"&&kind!="shared"&&kind!="static"&&kind!="cpp")throw Error("invalid AOT output kind");
        auto m=from_ir?jir2::read(input):jir2::from_source(input,o);
        if(kind=="shared"||kind=="static"){if(!m.library)throw Error("library output requires library JIR2 mode");}
        if(kind=="native"&&m.library)throw Error("library JIR2 cannot be linked as executable");
        if(kind=="cpp"){write_text(output,jir2::cpp(m));return {true,"JIR2 native C++ source emitted: "+output};}
        if(!o.native_imports.empty())throw Error("portable AOT does not accept PE --import mappings; link a platform library");
        auto tc=portable_driver::toolchain(target,o);portable_driver::Temp temp;
        auto source=temp.dir/"native.cpp";write_text(source,jir2::cpp(m));
        size_t count=0;for(auto&f:m.p.funcs)count+=f.code.size();
        // Keep optimizer work bounded for enormous generated functions. The
        // Jau-level code is always compiled, never executed during compilation.
        const int effective=count>20000&&o.optimize>1?1:o.optimize;
        std::vector<std::string> cmd{tc.cxx};cmd.insert(cmd.end(),tc.flags.begin(),tc.flags.end());
        cmd.insert(cmd.end(),{"-std=c++17","-O"+std::to_string(effective),"-fno-unroll-loops","-ffunction-sections","-fdata-sections"});
        if(!tc.windows)cmd.push_back("-fPIC");
        bool object=kind=="obj"||kind=="static";
        fs::path final=fs::absolute(output);if(final.has_parent_path())fs::create_directories(final.parent_path());
        fs::path intermediate=temp.dir/(tc.windows?"native.obj":"native.o");
        fs::path built=temp.dir/(kind=="shared"?(tc.windows?"output.dll":"output.so"):(tc.windows?"output.exe":"output"));
        if(object){cmd.push_back("-c");built=intermediate;}else if(kind=="shared")cmd.push_back("-shared");
        else if(tc.android)cmd.push_back("-pie");
        cmd.push_back(source.string());
        if(!object){
            for(auto&x:o.native_inputs)cmd.push_back(fs::absolute(x).string());
            for(auto&x:o.system_libs){if(fs::exists(x)||fs::path(x).has_parent_path())cmd.push_back(fs::absolute(x).string());else cmd.push_back("-l"+x);}
            if(!tc.windows){cmd.push_back("-ldl");cmd.push_back("-pthread");cmd.push_back("-Wl,--gc-sections");}
            if(tc.android)cmd.push_back("-static-libstdc++");
        }else if(!o.native_inputs.empty()||!o.system_libs.empty())throw Error("portable objects support explicit link inputs at final link only");
        cmd.push_back("-o");cmd.push_back(built.string());
        if(portable_driver::run(cmd)!=0||!fs::is_regular_file(built))throw Error("portable native compiler failed for "+target);
        if(kind=="static"){
            auto archive=temp.dir/"output.a";if(portable_driver::run({tc.ar,"rcs",archive.string(),built.string()})!=0)throw Error("native archive writer failed");built=archive;
        }
        fs::copy_file(built,final,fs::copy_options::overwrite_existing);
        std::string msg="native JIR2 AOT "+kind+" built: "+output+" ("+target+", O"+std::to_string(effective)+")";
        if(effective!=o.optimize)msg+=" [large IR optimization budget: requested O"+std::to_string(o.optimize)+"]";
        return {true,msg};
    }catch(const std::exception&e){return {false,e.what()};}
}
