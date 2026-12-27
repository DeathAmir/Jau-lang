class RuntimeBuiltins {
    std::unordered_set<int64_t> ffi_modules;
    std::unordered_map<int64_t,std::shared_ptr<std::string>> ffi_strings;
    std::string ffi_error;
    static void close_module_handle(int64_t raw){if(!raw)return;
#ifdef _WIN32
        FreeLibrary(reinterpret_cast<HMODULE>(static_cast<uintptr_t>(raw)));
#else
        dlclose(reinterpret_cast<void*>(static_cast<uintptr_t>(raw)));
#endif
    }
public:
    Value builtin(int id,std::vector<Value>& stack,size_t base=0){
        auto pop=[&](){if(stack.size()<=base)throw Error("runtime stack underflow");auto v=std::move(stack.back());stack.pop_back();return v;};
        if(id==-1){auto v=pop();std::cout<<v.str()<<"\n";return Value();}
        if(id==-2){auto n=std::chrono::steady_clock::now().time_since_epoch();return std::chrono::duration<double>(n).count();}
        if(id==-3){auto v=pop();if(auto a=std::get_if<ArrayPtr>(&v.data))return (int64_t)((*a)?(*a)->size():0);return (int64_t)v.str().size();}
        if(id==-4)return pop().str();
        if(id==-5){auto v=pop();return (int64_t)std::stoll(v.str());}
        if(id==-6){auto path=pop().str();return read_text(path);}
        if(id==-7){auto content=pop().str();auto path=pop().str();write_text(path,content);return true;}
        if(id==-8){auto needle=pop().str(),hay=pop().str();return hay.find(needle)!=std::string::npos;}
        if(id==-9){auto prefix=pop().str(),sv=pop().str();return sv.rfind(prefix,0)==0;}
        if(id==-10)return (int64_t)g_runtime_args.size();
        if(id==-11){auto q=as_int(pop());return q>=0&&q<(int64_t)g_runtime_args.size()?Value(g_runtime_args[(size_t)q]):Value("");}
        if(id==-12){auto k=pop().str();const char*v=std::getenv(k.c_str());return std::string(v?v:"");}
        if(id==-13)return fs::exists(pop().str());
        if(id==-14){auto q=pop().str();std::error_code ec;bool ok=fs::create_directories(q,ec)||fs::exists(q);return ok&&!ec;}
        if(id==-15){auto q=pop().str();std::error_code ec;bool ok=fs::remove(q,ec);return ok&&!ec;}
        if(id==-16){auto b=pop().str(),a=pop().str();return (fs::path(a)/b).lexically_normal().string();}
        if(id==-17)return fs::current_path().string();
        if(id==-18){auto u=pop().str();return http_get_external(u);}
        if(id==-19){auto path=pop().str(),u=pop().str();write_text(path,http_get_external(u));return true;}
        if(id==-20){auto n=as_int(pop()),pos=as_int(pop());auto sv=pop().str();if(pos<0)pos=0;if(n<0)n=0;if((size_t)pos>=sv.size())return std::string("");return sv.substr((size_t)pos,(size_t)n);}
        if(id==-21){auto pos=as_int(pop());auto sv=pop().str();return pos>=0&&(size_t)pos<sv.size()?std::string(1,sv[(size_t)pos]):std::string("");}
        if(id==-22){auto needle=pop().str(),sv=pop().str();auto q=sv.find(needle);return q==std::string::npos?(int64_t)-1:(int64_t)q;}
        if(id==-23)return trim_copy(pop().str());
        if(id==-24)return upper_copy(pop().str());
        if(id==-25)return lower_copy(pop().str());
        if(id==-26){auto b=pop().str(),a=pop().str(),sv=pop().str();return replace_all(sv,a,b);}
        if(id==-27){auto key=pop().str(),text=pop().str();return manifest_value(text,key);}
        if(id==-28)return (int64_t)fnv1a64(pop().str());
        if(id==-29){auto value=pop(),arr=pop();auto a=std::get_if<ArrayPtr>(&arr.data);if(!a||!*a)throw Error("push expects array");(*a)->push_back(value);return (int64_t)(*a)->size();}
        if(id==-30){auto arr=pop();auto a=std::get_if<ArrayPtr>(&arr.data);if(!a||!*a||(*a)->empty())return Value();auto v=(*a)->back();(*a)->pop_back();return v;}
        if(id==-31){auto sep=pop().str();auto arr=pop();auto a=std::get_if<ArrayPtr>(&arr.data);if(!a||!*a)throw Error("join expects array");std::string out;for(size_t i=0;i<(*a)->size();++i){if(i)out+=sep;out+=(*a)->at(i).str();}return out;}
        if(id==-32){auto sep=pop().str(),sv=pop().str();auto a=std::make_shared<Array>();if(sep.empty()){for(char c:sv)a->push_back(std::string(1,c));return a;}size_t pos=0;for(;;){auto q=sv.find(sep,pos);if(q==std::string::npos){a->push_back(sv.substr(pos));break;}a->push_back(sv.substr(pos,q-pos));pos=q+sep.size();}return a;}
        if(id==-33){std::string line;std::getline(std::cin,line);return line;}
        if(id==-34){auto ms=as_int(pop());if(ms>0)std::this_thread::sleep_for(std::chrono::milliseconds(ms));return Value();}
        if(id==-35){
#ifdef _WIN32
            return std::string("windows");
#elif defined(__ANDROID__)
            return std::string("android");
#elif __APPLE__
            return std::string("macos");
#else
            return std::string("linux");
#endif
        }
        if(id==-36){
#if defined(__aarch64__) || defined(_M_ARM64)
            return std::string("arm64");
#elif defined(__arm__) || defined(_M_ARM)
            return std::string("arm");
#elif defined(__x86_64__) || defined(_M_X64)
            return std::string("x86_64");
#elif defined(__i386__) || defined(_M_IX86)
            return std::string("x86");
#else
            return std::string("unknown");
#endif
        }
        if(id==-37)return fs::temp_directory_path().string();
        if(id==-38){auto max=as_int(pop());if(max<=0)return (int64_t)0;static thread_local std::mt19937_64 rng(std::random_device{}());std::uniform_int_distribution<int64_t>d(0,max-1);return d(rng);}
        if(id==-39){auto path=pop().str();auto a=std::make_shared<Array>();std::error_code ec;if(fs::exists(path,ec))for(auto&entry:fs::directory_iterator(path,ec))a->push_back(entry.path().filename().string());return a;}
        if(id==-40){auto path=pop().str();std::error_code ec;auto n=fs::file_size(path,ec);return ec?(int64_t)-1:(int64_t)n;}
        if(id==-41){auto path=pop().str();std::error_code ec;auto n=fs::remove_all(path,ec);return ec?(int64_t)-1:(int64_t)n;}
        if(id==-42){auto output=pop().str(),root=pop().str();return package_pack(root,output);}
        if(id==-43){auto dest=pop().str(),archive=pop().str();return package_extract(archive,dest);}
        if(id==-44){return package_manifest(pop().str());}
        if(id==-45){return package_verify(pop().str());}
        if(id==-46){auto n=std::chrono::steady_clock::now().time_since_epoch();return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(n).count();}
        if(id==-47){auto n=std::chrono::steady_clock::now().time_since_epoch();return (int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(n).count();}
        if(id==-48){auto text=pop().str();try{JsonParser(text).parse();return true;}catch(...){return false;}}
        if(id==-49){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();auto v=json_path(root,path);if(!v)throw Error("JSON path not found: "+path);return json_scalar_or_dump(*v);}
        if(id==-50){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();auto v=json_path(root,path);if(!v)throw Error("JSON path not found: "+path);if(v->kind!=JsonValue::JString)throw Error("JSON value at "+path+" is not a string");return v->text;}
        if(id==-51){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();auto v=json_path(root,path);if(!v)throw Error("JSON path not found: "+path);if(v->kind!=JsonValue::JNumber)throw Error("JSON value at "+path+" is not a number");return as_int(Value(v->number));}
        if(id==-52){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();auto v=json_path(root,path);if(!v)throw Error("JSON path not found: "+path);if(v->kind!=JsonValue::JBool)throw Error("JSON value at "+path+" is not a boolean");return v->boolean;}
        if(id==-53)return json_escape_impl(pop().str());
        if(id==-54){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();auto v=json_path(root,path);if(!v)return std::string("missing");static const char*names[]={"null","bool","number","string","array","object"};return std::string(names[(int)v->kind]);}
        if(id==-55){auto path=pop().str(),text=pop().str();auto root=JsonParser(text).parse();return json_path(root,path)!=nullptr;}
        if(id==-56){
            auto path=pop().str();ffi_error.clear();
#ifdef _WIN32
            HMODULE h=LoadLibraryA(path.c_str());if(!h){ffi_error="LoadLibrary failed (win32="+std::to_string((unsigned long)GetLastError())+")";return (int64_t)0;}
            int64_t raw=(int64_t)(uintptr_t)h;
#else
            dlerror();void* h=dlopen(path.c_str(),RTLD_NOW|RTLD_LOCAL);if(!h){const char*e=dlerror();ffi_error=e?e:"dlopen failed";return (int64_t)0;}int64_t raw=(int64_t)(uintptr_t)h;
#endif
            ffi_modules.insert(raw);return raw;
        }
        if(id==-57){
            auto name=pop().str();auto raw=as_int(pop());ffi_error.clear();if(!raw||!ffi_modules.count(raw)){ffi_error="dll_symbol received unknown module handle";return (int64_t)0;}
#ifdef _WIN32
            auto p=GetProcAddress(reinterpret_cast<HMODULE>((uintptr_t)raw),name.c_str());if(!p){ffi_error="GetProcAddress failed for "+name+" (win32="+std::to_string((unsigned long)GetLastError())+")";return (int64_t)0;}return (int64_t)(uintptr_t)p;
#else
            dlerror();void*p=dlsym(reinterpret_cast<void*>((uintptr_t)raw),name.c_str());const char*e=dlerror();if(e){ffi_error=e;return (int64_t)0;}return (int64_t)(uintptr_t)p;
#endif
        }
        if(id==-58){auto raw=as_int(pop());if(!raw)return false;auto it=ffi_modules.find(raw);if(it==ffi_modules.end()){ffi_error="dll_close received an unknown module handle";return false;}close_module_handle(raw);ffi_modules.erase(it);return true;}
        if(id==-59){auto fn=as_int(pop());if(!fn)throw Error("dll_call0 received null function pointer");using F=std::intptr_t(*)();return (int64_t)reinterpret_cast<F>((uintptr_t)fn)();}
        if(id==-60){auto a=as_int(pop()),fn=as_int(pop());if(!fn)throw Error("dll_call1 received null function pointer");using F=std::intptr_t(*)(std::intptr_t);return (int64_t)reinterpret_cast<F>((uintptr_t)fn)((std::intptr_t)a);}
        if(id==-61){auto b=as_int(pop()),a=as_int(pop()),fn=as_int(pop());if(!fn)throw Error("dll_call2 received null function pointer");using F=std::intptr_t(*)(std::intptr_t,std::intptr_t);return (int64_t)reinterpret_cast<F>((uintptr_t)fn)((std::intptr_t)a,(std::intptr_t)b);}
        if(id==-62){auto c=as_int(pop()),b=as_int(pop()),a=as_int(pop()),fn=as_int(pop());if(!fn)throw Error("dll_call3 received null function pointer");using F=std::intptr_t(*)(std::intptr_t,std::intptr_t,std::intptr_t);return (int64_t)reinterpret_cast<F>((uintptr_t)fn)((std::intptr_t)a,(std::intptr_t)b,(std::intptr_t)c);}
        if(id==-63){auto d=as_int(pop()),c=as_int(pop()),b=as_int(pop()),a=as_int(pop()),fn=as_int(pop());if(!fn)throw Error("dll_call4 received null function pointer");using F=std::intptr_t(*)(std::intptr_t,std::intptr_t,std::intptr_t,std::intptr_t);return (int64_t)reinterpret_cast<F>((uintptr_t)fn)((std::intptr_t)a,(std::intptr_t)b,(std::intptr_t)c,(std::intptr_t)d);}
        if(id==-64){auto text=pop().str();auto hold=std::make_shared<std::string>(std::move(text));int64_t raw=(int64_t)(uintptr_t)hold->c_str();ffi_strings[raw]=std::move(hold);return raw;}
        if(id==-65){auto raw=as_int(pop());return ffi_strings.erase(raw)>0;}
        if(id==-66)return ffi_error;
        throw Error("bad builtin");
    }
    ~RuntimeBuiltins(){for(auto raw:ffi_modules)close_module_handle(raw);}
};
