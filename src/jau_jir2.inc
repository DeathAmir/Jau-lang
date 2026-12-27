// JIR2 is a flat, validated stack assembly. It lowers to native functions and
// labels; no bytecode interpreter or embedded JBC is included in its output.
#include "jau_portable_runtime_data.hpp"

namespace jir2 {
static const char* const mnemonics[]={
    "ld.const","ld.null","ld.global","st.global","ld.local","st.local","drop",
    "alu.add","alu.sub","alu.mul","alu.div","alu.mod","alu.neg","alu.not","alu.bitnot",
    "cmp.eq","cmp.ne","cmp.lt","cmp.le","cmp.gt","cmp.ge","logic.and","logic.or",
    "bit.and","bit.or","bit.xor","bit.shl","bit.shr","br","br.false","array.new",
    "array.get","call","ret","halt","array.set"
};
static_assert(sizeof(mnemonics)/sizeof(mnemonics[0])==(size_t)Op::SetIndex+1,"JIR2 opcode mismatch");
struct Module { Program p; bool library=false; };
static std::string symbol(std::string n){for(auto&c:n)if(c=='.')c='_';return n;}
static void validate(const Module&m){
    const auto& p=m.p;
    if(p.funcs.empty()||p.funcs[0].arity||p.funcs.size()>65536||p.consts.size()>1000000||p.globals.size()>1000000||p.foreigns.size()>4096)throw Error("JIR2 module limits");
    std::unordered_set<std::string> symbols;
    for(const auto& f:p.foreigns){if(!native_ir::ident(f.name)||f.arity<0||f.arity>64||!symbols.insert(symbol(f.name)).second)throw Error("invalid/duplicate JIR2 foreign symbol");}
    size_t instructions=0;
    for(size_t k=0;k<p.funcs.size();++k){
        const auto& f=p.funcs[k];size_t n=f.code.size();
        if(k&&(!native_ir::ident(f.name)||!symbols.insert("jau_fn_"+symbol(f.name)).second))throw Error("invalid/duplicate JIR2 function");
        if(f.arity<0||f.locals<f.arity||f.locals>65536||f.arity>4096||!n||(instructions+=n)>1000000)throw Error("JIR2 function limits");
        auto effects=[&](const Ins&i)->std::pair<int,int>{
            auto range=[&](size_t lim){if(i.a<0||(size_t)i.a>=lim)throw Error("JIR2 operand out of range");};
            switch(i.op){
                case Op::Const:range(p.consts.size());return {0,1};
                case Op::Null:return {0,1};
                case Op::LoadG:range(p.globals.size());return {0,1};
                case Op::StoreG:range(p.globals.size());return {1,1};
                case Op::LoadL:range((size_t)f.locals);return {0,1};
                case Op::StoreL:range((size_t)f.locals);return {1,1};
                case Op::Pop:return {1,0};
                case Op::Neg:case Op::Not:case Op::BitNot:return {1,1};
                case Op::Jump:range(n);return {0,0};
                case Op::JumpFalse:range(n);return {1,1};
                case Op::MakeArray:if(i.a<0||i.a>1000000)throw Error("JIR2 array count");return {i.a,1};
                case Op::Call:
                    if(i.a>=0){range(p.funcs.size());return {p.funcs[i.a].arity,1};}
                    if(i.a>=-66)return {builtin_arity(i.a),1};
                    if(i.a<=-1000&&(-1000LL-i.a)<(int64_t)p.foreigns.size())return {p.foreigns[(size_t)(-1000LL-i.a)].arity,1};
                    throw Error("JIR2 call target");
                case Op::SetIndex:return {3,1};
                case Op::Ret:return {1,0};case Op::Halt:return {0,0};
                default:if((unsigned)i.op>(unsigned)Op::SetIndex)throw Error("unknown JIR2 instruction");return {2,1};
            }
        };
        // Validate even unreachable instructions; then dataflow-check reachable
        // stack heights. Each instruction is queued at most once.
        for(auto&i:f.code)effects(i);
        std::vector<int> heights(n,-1);std::vector<size_t> work{0};heights[0]=0;
        auto edge=[&](size_t ip,int height){if(ip>=n)throw Error("JIR2 function falls through");if(heights[ip]<0){heights[ip]=height;work.push_back(ip);}else if(heights[ip]!=height)throw Error("JIR2 stack mismatch at branch");};
        for(size_t q=0;q<work.size();++q){
            size_t ip=work[q];auto ins=f.code[ip];auto effect=effects(ins);int h=heights[ip];
            if(h<effect.first)throw Error("JIR2 stack underflow");
            h=h-effect.first+effect.second;if(h>65536)throw Error("JIR2 stack limit");
            if(ins.op==Op::Ret||ins.op==Op::Halt)continue;
            if(ins.op==Op::Jump||ins.op==Op::JumpFalse)edge((size_t)ins.a,h);
            if(ins.op!=Op::Jump)edge(ip+1,h);
        }
    }
}
static Module from_source(const std::string&input,const CompileOptions&o){
    auto ast=parse_file(input,o);BC bc;Module m{bc.compile(ast,0,true,o.library_mode),o.library_mode};validate(m);return m;
}
static void write(const Module&m,const std::string& output){
    std::ostringstream s;auto&p=m.p;
    s<<"JIR2 "<<(m.library?"library":"program")<<"\n.const "<<p.consts.size()<<"\n";
    for(auto&v:p.consts){
        if(auto x=std::get_if<int64_t>(&v.data))s<<"i64 "<<*x;
        else if(auto x=std::get_if<double>(&v.data))s<<"f64 "<<std::setprecision(17)<<*x;
        else if(auto x=std::get_if<bool>(&v.data))s<<"bool "<<(*x?1:0);
        else if(auto x=std::get_if<std::string>(&v.data))s<<"str "<<std::quoted(*x);
        else throw Error("unsupported JIR2 constant");
        s<<"\n";
    }
    s<<".globals "<<p.globals.size()<<"\n";for(auto&n:p.globals)s<<std::quoted(n)<<"\n";
    s<<".foreign "<<p.foreigns.size()<<"\n";for(auto&f:p.foreigns)s<<std::quoted(f.name)<<" "<<f.arity<<"\n";
    s<<".code "<<p.funcs.size()<<"\n";
    for(auto&f:p.funcs){s<<".proc "<<std::quoted(f.name)<<" "<<f.arity<<" "<<f.locals<<" "<<f.code.size()<<"\n";
        for(size_t i=0;i<f.code.size();++i)s<<i<<" "<<mnemonics[(size_t)f.code[i].op]<<" "<<f.code[i].a<<"\n";
        s<<".end\n";
    }
    write_text(output,s.str());
}
static Module read(const std::string&input){
    if(fs::file_size(input)>64u*1024u*1024u)throw Error("JIR2 file limit");
    std::ifstream in(input,std::ios::binary);if(!in)throw Error("cannot open JIR2");
    native_ir::Reader r{in};auto expect=[&](const char* t){if(r.token()!=t)throw Error(std::string("JIR2 expected ")+t);};
    auto count=[&](size_t limit){auto n=r.integer();if(n<0||(uint64_t)n>limit)throw Error("JIR2 count limit");return (size_t)n;};
    expect("JIR2");auto mode=r.token();if(mode!="library"&&mode!="program")throw Error("invalid JIR2 mode");Module m; m.library=mode=="library";
    expect(".const");auto n=count(1000000);
    for(size_t i=0;i<n;++i){auto t=r.token();
        if(t=="i64")m.p.consts.emplace_back(r.integer());
        else if(t=="f64"){auto tok=r.token();size_t used=0;double v=std::stod(tok,&used);if(used!=tok.size()||!std::isfinite(v))throw Error("invalid JIR2 double");m.p.consts.emplace_back(v);}
        else if(t=="bool")m.p.consts.emplace_back(r.flag());
        else if(t=="str")m.p.consts.emplace_back(r.quoted());
        else throw Error("unknown JIR2 constant");
    }
    expect(".globals");n=count(1000000);for(size_t i=0;i<n;++i)m.p.globals.push_back(r.name());
    expect(".foreign");n=count(4096);for(size_t i=0;i<n;++i)m.p.foreigns.push_back({r.name(),(int)count(64)});
    expect(".code");n=count(65536);size_t total=0;
    std::unordered_map<std::string,Op> ops;for(size_t i=0;i<sizeof(mnemonics)/sizeof(mnemonics[0]);++i)ops.emplace(mnemonics[i],(Op)i);
    for(size_t i=0;i<n;++i){expect(".proc");Fun f;f.name=r.quoted();f.arity=(int)count(4096);f.locals=(int)count(65536);auto len=count(1000000);total+=len;if(total>1000000)throw Error("JIR2 instruction limit");
        for(size_t j=0;j<len;++j){if(count(1000000)!=j)throw Error("invalid JIR2 instruction label");auto op=ops.find(r.token());if(op==ops.end())throw Error("unknown JIR2 opcode");auto a=r.integer();if(a<INT32_MIN||a>INT32_MAX)throw Error("JIR2 operand overflow");f.code.push_back({op->second,(int32_t)a});}
        expect(".end");m.p.funcs.push_back(std::move(f));
    }
    in>>std::ws;if(in.peek()!=std::char_traits<char>::eof())throw Error("trailing JIR2 input");validate(m);return m;
}
static std::string cpp_string(const std::string& s){
    // Use fixed-width octal escapes: no code or preprocessor injection.
    std::string out="\"";for(unsigned char c:s){if(c>=32&&c<=126&&c!='"'&&c!='\\'&&c!='?')out+=(char)c;else{out+='\\';out+=(char)('0'+(c>>6));out+=(char)('0'+((c>>3)&7));out+=(char)('0'+(c&7));}}return out+"\"";
}
static std::string constant(const Value&v){
    if(auto p=std::get_if<int64_t>(&v.data))return "Value(signed_bits(UINT64_C("+std::to_string((uint64_t)*p)+")))";
    if(auto p=std::get_if<bool>(&v.data))return *p?"Value(true)":"Value(false)";
    if(auto p=std::get_if<double>(&v.data)){std::ostringstream s;s<<std::scientific<<std::setprecision(17)<<*p;return "Value("+s.str()+")";}
    if(auto p=std::get_if<std::string>(&v.data))return "Value(std::string("+cpp_string(*p)+","+std::to_string(p->size())+"))";
    throw Error("unsupported constant");
}
static std::string cpp(const Module&m){
    const auto&p=m.p;std::ostringstream o;
    for(auto chunk:jau_portable_runtime_chunks)o<<chunk;
    o<<"\nnamespace jau {\n";
    for(size_t i=0;i<p.funcs.size();++i)o<<"static Value f"<<i<<"(NativeContext&,std::vector<Value>);\n";
    // Foreign names are validated; use C ABI, word-sized arguments.
    for(auto&f:p.foreigns){o<<"extern \"C\" intptr_t "<<symbol(f.name)<<"(";for(int j=0;j<f.arity;++j){if(j)o<<",";o<<"intptr_t";}o<<");\n";}
    for(size_t k=0;k<p.funcs.size();++k){
        auto&f=p.funcs[k];
        o<<"static Value f"<<k<<"(NativeContext& c,std::vector<Value> l){NativeContext::Guard guard(c);l.resize("<<f.locals<<");std::vector<Value> s;\n";
        std::unordered_set<size_t> labels{0};for(auto&i:f.code)if(i.op==Op::Jump||i.op==Op::JumpFalse)labels.insert((size_t)i.a);
        for(size_t ip=0;ip<f.code.size();++ip){
            auto i=f.code[ip];if(labels.count(ip))o<<"L"<<ip<<":;\n";
            auto binary=[&](const char* expr){o<<"{auto b=take(s);auto a=take(s);s.emplace_back("<<expr<<");}\n";};
            auto unary=[&](const char* expr){o<<"{auto a=take(s);s.emplace_back("<<expr<<");}\n";};
            switch(i.op){
            case Op::Const:o<<"s.push_back("<<constant(p.consts[i.a])<<");\n";break;
            case Op::Null:o<<"s.emplace_back();\n";break;
            case Op::LoadG:o<<"s.push_back(c.globals["<<i.a<<"]);\n";break;
            case Op::StoreG:o<<"c.globals["<<i.a<<"]=peek(s);\n";break;
            case Op::LoadL:o<<"s.push_back(l["<<i.a<<"]);\n";break;
            case Op::StoreL:o<<"l["<<i.a<<"]=peek(s);\n";break;
            case Op::Pop:o<<"take(s);\n";break;
            case Op::Add:binary("addv(a,b)");break;case Op::Sub:binary("subv(a,b)");break;case Op::Mul:binary("mulv(a,b)");break;
            case Op::Div:binary("native_div(a,b)");break;case Op::Mod:binary("native_mod(a,b)");break;
            case Op::Neg:unary("std::holds_alternative<int64_t>(a.data)?Value(wrapped_neg(std::get<int64_t>(a.data))):Value(-as_double(a))");break;
            case Op::Not:unary("!a.truthy()");break;case Op::BitNot:unary("int64_t(~as_int(a))");break;
            case Op::Eq:binary("native_eq(a,b)");break;case Op::Ne:binary("!native_eq(a,b)");break;case Op::Lt:binary("as_double(a)<as_double(b)");break;case Op::Le:binary("as_double(a)<=as_double(b)");break;case Op::Gt:binary("as_double(a)>as_double(b)");break;case Op::Ge:binary("as_double(a)>=as_double(b)");break;
            case Op::And:binary("a.truthy()&&b.truthy()");break;case Op::Or:binary("a.truthy()||b.truthy()");break;
            case Op::BitAnd:binary("int64_t(as_int(a)&as_int(b))");break;case Op::BitOr:binary("int64_t(as_int(a)|as_int(b))");break;case Op::BitXor:binary("int64_t(as_int(a)^as_int(b))");break;
            case Op::Shl:binary("native_shift(a,b,false)");break;case Op::Shr:binary("native_shift(a,b,true)");break;
            case Op::Jump:o<<"goto L"<<i.a<<";\n";break;case Op::JumpFalse:o<<"if(!peek(s).truthy())goto L"<<i.a<<";\n";break;
            case Op::MakeArray:o<<"s.emplace_back(std::make_shared<Array>(take_args(s,"<<i.a<<")));\n";break;
            case Op::Index:binary("native_index(a,b)");break;
            case Op::SetIndex:o<<"{auto x=take(s);auto b=take(s);auto a=take(s);s.push_back(native_set(a,b,x));}\n";break;
            case Op::Call:
                if(i.a>=0)o<<"{auto v=take_args(s,"<<p.funcs[i.a].arity<<");s.push_back(f"<<i.a<<"(c,std::move(v)));}\n";
                else if(i.a>=-66)o<<"{auto v=c.builtins.builtin("<<i.a<<",s);s.push_back(std::move(v));}\n";
                else{auto& f=p.foreigns[(size_t)(-1000LL-i.a)];o<<"{auto v=take_args(s,"<<f.arity<<");s.emplace_back(int64_t("<<symbol(f.name)<<"(";for(int j=0;j<f.arity;++j){if(j)o<<",";o<<"native_word(v["<<j<<"])";}o<<")));}\n";}break;
            case Op::Ret:o<<"return take(s);\n";break;case Op::Halt:o<<"return Value();\n";break;
            }
        }
        o<<"throw Error(\"native function fell through\");}\n";
    }
    if(m.library){
        o<<"static NativeContext module("<<p.globals.size()<<");static std::once_flag initialized;static std::mutex module_lock;\n";
        for(size_t k=1;k<p.funcs.size();++k){auto&f=p.funcs[k];o<<"extern \"C\" ";
            o<<"\n#ifdef _WIN32\n__declspec(dllexport)\n#endif\n intptr_t jau_fn_"<<symbol(f.name)<<"(";for(int j=0;j<f.arity;++j){if(j)o<<",";o<<"intptr_t a"<<j;}o<<"){try{std::lock_guard<std::mutex> lock(module_lock);std::call_once(initialized,[]{f0(module,{});});auto v=f"<<k<<"(module,{";
            for(int j=0;j<f.arity;++j){if(j)o<<",";o<<"Value(int64_t(a"<<j<<"))";}o<<"});if(std::holds_alternative<std::string>(v.data))throw Error(\"cannot return string over word ABI\");return native_word(v);}catch(const std::exception& e){std::cerr<<e.what()<<'\\n';std::abort();}}\n";
        }
        o<<"}\n";
    }else{
        o<<"}\nint main(int argc,char** argv){try{for(int i=1;i<argc;++i)jau::g_runtime_args.push_back(argv[i]);jau::NativeContext c("<<p.globals.size()<<");jau::f0(c,{});return 0;}catch(const std::exception& e){std::cerr<<\"jau: \"<<e.what()<<'\\n';return 1;}}\n";
    }
    return o.str();
}
} // namespace jir2

Result emit_jir2(const std::string&input,const std::string&output,const CompileOptions&o){
    try{auto m=jir2::from_source(input,o);jir2::write(m,output);return {true,"JIR2 assembly emitted: "+output};}catch(const std::exception&e){return {false,e.what()};}
}

Result emit_portable_header(const std::string&input,const std::string&output,const CompileOptions&o){
    try{auto opts=o;opts.library_mode=true;auto m=jir2::from_source(input,opts);std::ostringstream h;
        h<<"#pragma once\n#include <stdint.h>\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n";
        for(size_t k=1;k<m.p.funcs.size();++k){auto&f=m.p.funcs[k];h<<"intptr_t jau_fn_"<<jir2::symbol(f.name)<<"(";if(!f.arity)h<<"void";for(int j=0;j<f.arity;++j){if(j)h<<",";h<<"intptr_t";}h<<");\n";}
        h<<"#ifdef __cplusplus\n}\n#endif\n";write_text(output,h.str());return {true,"JIR2 C ABI header: "+output};
    }catch(const std::exception&e){return {false,e.what()};}
}
