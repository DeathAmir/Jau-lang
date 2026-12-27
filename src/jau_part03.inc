    }}return Value();}
};

static std::vector<std::unique_ptr<Stmt>> parse_file(const std::string&input,const CompileOptions&o){Lexer l(expand_imports(input,o));Parser p(l.scan());return p.parse();}
static Program compile_program(const std::string&input,const CompileOptions&o){auto ast=parse_file(input,o);BC b;return b.compile(ast,o.optimize);}

class AOT {
    std::string target; bool is64=false, win=false, library=false; int optimize=0,label=0; std::ostringstream o;
    std::unordered_map<std::string,Stmt*> funcs; std::unordered_set<std::string> externs; std::unordered_map<std::string,size_t> extern_arities; std::vector<std::string> native_symbols;
    // AOT string literals are pooled and emitted after code generation. Keeping
    // ownership here prevents temporary pointers from leaking into generated code.
    std::vector<std::pair<std::string,std::string>> string_literals; int string_serial=0;
    struct Ctx{std::unordered_map<std::string,int> locals,params;int next=0,depth=0;std::unordered_set<std::string> constants;std::unordered_map<std::string,std::string> register_locals;std::vector<std::string> saved_regs;std::string end,ns;std::vector<std::string> breaks,continues;}; Ctx c;
    std::string L(){return ".L"+std::to_string(label++);} int word()const{return is64?8:4;}
    std::string clean(const std::string&n)const{std::string r;for(unsigned char ch:n)r+=(std::isalnum(ch)||ch=='_')?(char)ch:'_';return r;}
    std::string sym(const std::string&n)const{return "jau_fn_"+clean(n);}
    static std::string canonical_foreign(std::string n){
        if(n.rfind("__imp_",0)==0)n=n.substr(6);else if(n.rfind("_imp__",0)==0)n=n.substr(6);
        while(n.size()>1&&n[0]=='_')n.erase(n.begin());
        auto at=n.find('@');if(at!=std::string::npos){bool digits=at+1<n.size();for(size_t i=at+1;i<n.size();++i)digits=digits&&std::isdigit((unsigned char)n[i]);if(digits)n=n.substr(0,at);}
        return n;
    }
    std::string foreign_sym(const std::string&n)const{
        std::string wanted=canonical_foreign(clean(n));
        for(auto&actual:native_symbols)if(actual==clean(n))return actual;
        std::string match;
        for(auto&actual:native_symbols)if(canonical_foreign(actual)==wanted){if(!match.empty()&&match!=actual)return clean(n);match=actual;}
        return match.empty()?clean(n):match;
    }
    bool has_native_symbol(const std::string&n)const{std::string wanted=canonical_foreign(clean(n));for(auto&actual:native_symbols)if(canonical_foreign(actual)==wanted)return true;return false;}
    static std::string asm_string(std::string v){
        std::string r; r.reserve(v.size()+8);
        for(unsigned char c:v){if(c=='\\')r+="\\\\";else if(c=='\"')r+="\\\"";else if(c=='\n')r+="\\n";else if(c=='\r')r+="\\r";else if(c=='\t')r+="\\t";else if(c==0)r+="\\0";else r+=(char)c;}
        return r;
    }
    std::string intern_string(const std::string&v){std::string lab=".Ljau_str_"+std::to_string(string_serial++);string_literals.push_back({lab,v});return lab;}
    void emit_puts_literal(const std::string&v){
        std::string lab=intern_string(v);
        if(is64){
            o<<"  lea "<<(win?"rcx":"rdi")<<", [rip+"<<lab<<"]\n";
            call64(win?"puts":"puts@PLT");
        }else{int pad=padding(1);reserve(pad);push_offset(lab);o<<"  call puts\n";release(pad+1);}
        o<<"  xor eax,eax\n";push(is64?"rax":"eax");
    }
    int slot(const std::string& n){
        auto it=c.locals.find(n);
        if(it==c.locals.end())throw Error("undeclared native variable: "+n);
        return it->second;
    }
    void declare(const std::string& n,bool constant=false){
        if(c.params.count(n)||c.locals.count(n)){
            if(constant||c.constants.count(n))throw Error("duplicate const/native variable: "+n);
            return;
        }
        // Keep frames below a page: Windows x64 needs stack probes for larger frames.
        if(c.next>=256)throw Error("native local frame exceeds 256 slots");
        c.locals[n]=(++c.next)*word();
        if(constant)c.constants.insert(n);
    }
    void collect(Stmt* s){
        if(s->k==Stmt::FuncS)throw Error("nested native functions are not supported");
        if(s->k==Stmt::VarS)declare(s->name,s->constant);
        if(s->init)collect(s->init.get());
        for(auto&x:s->body)collect(x.get());
        for(auto&x:s->else_body)collect(x.get());
    }
    const char* acc()const{return is64?"rax":"eax";}
    const char* sp()const{return is64?"rsp":"esp";}
    void push(const std::string&r){o<<"  push "<<r<<"\n";++c.depth;}
    void pop(const std::string&r){if(c.depth<=0)throw Error("internal native stack underflow");o<<"  pop "<<r<<"\n";--c.depth;}
    void reserve(int n){if(n){o<<"  sub "<<sp()<<", "<<n*word()<<"\n";c.depth+=n;}}
    void release(int n){if(n>c.depth)throw Error("internal native stack underflow");if(n){o<<"  add "<<sp()<<", "<<n*word()<<"\n";c.depth-=n;}}
    int padding(int args=0)const{int alignment=is64?2:(win?1:4);return (alignment-(c.depth+args)%alignment)%alignment;}
    void call64(const std::string& name){
        int n=padding()+(win?4:0);reserve(n);o<<"  call "<<name<<"\n";release(n);
    }
    void push_offset(const std::string& label){o<<"  push OFFSET FLAT:"<<label<<"\n";++c.depth;}
    static bool has_call(const Expr* e){
        if(!e)return false;
        if(e->k==Expr::Call||has_call(e->a.get())||has_call(e->b.get()))return true;
        for(auto& child:e->args)if(has_call(child.get()))return true;
        return false;
    }
    static void scan_leaf(const Stmt* s,bool& leaf,bool& loop){
        if(!s)return;
        if(s->k==Stmt::WhileS||s->k==Stmt::ForS)loop=true;
        if(has_call(s->expr.get())||has_call(s->cond.get())||has_call(s->step.get()))leaf=false;
        scan_leaf(s->init.get(),leaf,loop);
        for(auto& child:s->body)scan_leaf(child.get(),leaf,loop);
        for(auto& child:s->else_body)scan_leaf(child.get(),leaf,loop);
    }
    void allocate_loop_registers(const Stmt* s){
        if(optimize<3)return;
        bool leaf=true,loop=false;scan_leaf(s,leaf,loop);if(!leaf||!loop)return;
        // Leaf functions have no call clobbers. Allocate a small, disjoint
        // bank of registers; x86 callee-saved registers get explicit save slots.
        std::vector<std::pair<int,std::string>> names;
        for(auto& kv:c.locals)names.push_back({kv.second,kv.first});
        std::sort(names.begin(),names.end());
        const std::vector<std::string> regs=is64?std::vector<std::string>{"r8","r9","r10","r11"}:std::vector<std::string>{"ebx","esi","edi"};
        for(size_t i=0;i<names.size()&&i<regs.size();++i){
            c.register_locals[names[i].second]=regs[i];if(!is64)c.saved_regs.push_back(regs[i]);
        }
    }
    std::string variable_operand(const std::string& n){
        auto r=c.register_locals.find(n);if(r!=c.register_locals.end())return r->second;
        auto p=c.params.find(n);if(p!=c.params.end())return "DWORD PTR [ebp+"+std::to_string(p->second)+"]";
        return std::string(is64?"QWORD PTR [rbp-":"DWORD PTR [ebp-")+std::to_string(slot(n))+"]";
    }
    void move_value(const std::string& dest,const std::string& source){if(dest!=source)o<<"  mov "<<dest<<", "<<source<<"\n";}
    void initialize_registers(const Stmt* fn){
        if(c.register_locals.empty())return;
        // Parameters are already spilled, so assigning r8/r9 cannot overwrite
        // an incoming Windows or System V register argument.
        if(is64){
            std::vector<std::pair<int,std::string>> assigned;
            for(auto& kv:c.register_locals)assigned.push_back({slot(kv.first),kv.second});
            std::sort(assigned.begin(),assigned.end());
            for(auto& kv:assigned){
                if(kv.first<=int(fn->params.size())*word())move_value(kv.second,"QWORD PTR [rbp-"+std::to_string(kv.first)+"]");
                else move_value(kv.second,"0");
            }
        }else for(size_t i=0;i<c.saved_regs.size();++i){
            move_value("DWORD PTR [ebp-"+std::to_string((c.next+int(i)+1)*word())+"]",c.saved_regs[i]);
            move_value(c.saved_regs[i],"0");
        }
    }
    void restore_registers(){
        for(size_t i=0;i<c.saved_regs.size();++i)
            move_value(c.saved_regs[i],"DWORD PTR [ebp-"+std::to_string((c.next+int(i)+1)*word())+"]");
    }
    void start_frame(int register_params){
        // Linux i386: after saving EBP the stack is 8 mod 16. x64: it is aligned.
        int bytes=(c.next+(int)c.saved_regs.size())*word();
        bytes=(bytes+15)&~15;
        if(!is64&&!win)bytes=((bytes+7)/16)*16+8;
        o<<(is64?"  push rbp\n  mov rbp,rsp\n":"  push ebp\n  mov ebp,esp\n");
        if(bytes)o<<"  sub "<<sp()<<", "<<bytes<<"\n";
        // Locals that are conditionally declared must never expose uninitialized stack data.
        if(c.next>register_params){
            o<<"  xor eax,eax\n";
            for(int i=register_params+1;i<=c.next;++i)o<<"  mov "<<(is64?"QWORD PTR [rbp-":"DWORD PTR [ebp-")<<i*word()<<"], "<<acc()<<"\n";
        }
    }
    void load_var(const std::string& n){move_value(acc(),variable_operand(n));push(acc());}
    bool simple_atom(Expr*e)const{
        if(!e)return false;if(e->k==Expr::Var)return true;if(e->k!=Expr::Lit)return false;return std::holds_alternative<int64_t>(e->v.data)||std::holds_alternative<bool>(e->v.data);
    }
    void atom_to(Expr*e,const std::string&reg){
        if(e->k==Expr::Lit){if(auto p=std::get_if<int64_t>(&e->v.data)){o<<"  mov "<<reg<<", "<<*p<<"\n";return;}if(auto p=std::get_if<bool>(&e->v.data)){o<<"  mov "<<reg<<", "<<(*p?1:0)<<"\n";return;}}
        if(e->k==Expr::Var){move_value(reg,variable_operand(e->text));return;}
        throw Error("internal AOT atom error");
    }
    void emit_args64(const std::vector<std::unique_ptr<Expr>>&args){
        static const std::vector<std::string> wregs={"rcx","rdx","r8","r9"};
        static const std::vector<std::string> lregs={"rdi","rsi","rdx","rcx","r8","r9"};
        const auto&regs=win?wregs:lregs;
        if(args.size()>regs.size())throw Error("AOT C ABI currently supports at most "+std::to_string(regs.size())+" integer arguments on "+target);
        for(auto q=args.rbegin();q!=args.rend();++q)ex(q->get());
        for(size_t i=0;i<args.size();++i)pop(regs[i]);
    }
    void emit_named_call(const std::string&name,const std::vector<std::unique_ptr<Expr>>&args,bool foreign){
        const std::string callee=foreign?foreign_sym(name):sym(name);
        if(!foreign&&funcs.at(name)->params.size()!=args.size())throw Error("native argument count mismatch: "+name);
        auto declaration=extern_arities.find(name);
        if(foreign&&declaration!=extern_arities.end()&&declaration->second!=args.size())throw Error("native argument count mismatch: "+name);
        if(is64){emit_args64(args);call64(callee);}
        else{
            if(args.size()>256)throw Error("native argument count exceeds 256");
            int pad=padding((int)args.size());reserve(pad);
            for(auto q=args.rbegin();q!=args.rend();++q)ex(q->get());
            o<<"  call "<<callee<<"\n";
            release(pad+(int)args.size());
        }
        push(acc());
    }
    void emit_time_ms(bool nanos){
        if(!win)throw Error("time.now_ms/time.now_ns AOT intrinsic is currently implemented for Windows targets; VM mode is cross-platform");
        // Do not emit unconditional .extern directives in the AOT header. jauas
        // promotes unresolved call targets to extern symbols only when a timing
        // intrinsic is actually referenced. This keeps ordinary C-ABI objects
        // free of unused GetTickCount/GetTickCount64 undefined symbols.
        if(is64){call64("GetTickCount64");if(nanos)o<<"  mov rcx, 1000000\n  imul rax, rcx\n";push("rax");}
        else{o<<"  call GetTickCount\n";if(nanos)o<<"  mov ecx, 1000000\n  imul eax, ecx\n";push("eax");}
    }
    std::unordered_map<const Expr*,std::optional<int64_t>> fold_cache;
    std::optional<int64_t> integer_constant(const Expr* e){
        if(!e)return {};
        auto found=fold_cache.find(e);
        if(found!=fold_cache.end())return found->second;
        auto value=evaluate_integer_constant(e);
        fold_cache.emplace(e,value);return value;
    }
    std::optional<int64_t> evaluate_integer_constant(const Expr* e){
        if(!e)return {};
        if(e->k==Expr::Lit){
            if(auto p=std::get_if<int64_t>(&e->v.data)){
                if(is64||(*p>=INT32_MIN&&*p<=INT32_MAX))return *p;
            }
            if(auto p=std::get_if<bool>(&e->v.data))return *p?1:0;
            return {};
        }
        if(e->k==Expr::Unary){
            auto a=integer_constant(e->a.get());if(!a)return {};
            if(e->text=="!")return !*a;
            if(e->text=="~")return ~*a;
            if(e->text=="-"&&*a!=(is64?INT64_MIN:INT32_MIN))return -*a;
            return {};
        }
        if(e->k!=Expr::Binary)return {};
        auto b=integer_constant(e->b.get());if(!b)return {};
        auto a=integer_constant(e->a.get());if(!a)return {};
        const auto& op=e->text;
        int64_t v=0;
        // The bounded arithmetic case avoids C++ signed overflow, for either target.
        if(op=="+"||op=="-"||op=="*"){
            if(*a < -1000000000||*a > 1000000000||*b < -1000000000||*b > 1000000000)return {};
            v=op=="+"?*a+*b:op=="-"?*a-*b:(*a)*(*b);
        }else if(op=="&")v=*a&*b;
        else if(op=="|")v=*a|*b;
        else if(op=="^")v=*a^*b;
        else if(op=="==")v=*a==*b;
        else if(op=="!=")v=*a!=*b;
        else if(op=="<")v=*a<*b;
        else if(op=="<=")v=*a<=*b;
        else if(op==">")v=*a>*b;
        else if(op==">=")v=*a>=*b;
        else if(op=="&&")v=*a&&*b;
        else if(op=="||")v=*a||*b;
        else if((op=="/"||op=="%")&&*b&& !(*a==(is64?INT64_MIN:INT32_MIN)&&*b==-1))v=op=="/"?*a / *b:*a % *b;
        else return {};
        if(!is64&&(v<INT32_MIN||v>INT32_MAX))return {};
        return v;
    }
    void operands_to_regs(Expr* e){
        if(optimize>=2&&simple_atom(e->b.get())){
            if(simple_atom(e->a.get()))atom_to(e->a.get(),acc());
            else{ex(e->a.get());pop(acc());}
            atom_to(e->b.get(),is64?"rcx":"ecx");
        }else{ex(e->a.get());ex(e->b.get());pop(is64?"rcx":"ecx");pop(acc());}
    }
    void branch_false(Expr* e,const std::string& label){
        if(optimize>=2&&e&&e->k==Expr::Binary){
            static const std::unordered_map<std::string,std::string> inverse={
                {"==","jne"},{"!=","je"},{"<","jge"},{"<=","jg"},{">","jle"},{">=","jl"}
            };
            auto inv=inverse.find(e->text);
            if(inv!=inverse.end()){
                operands_to_regs(e);o<<"  cmp "<<acc()<<", "<<(is64?"rcx":"ecx")<<"\n  "<<inv->second<<" "<<label<<"\n";return;
            }
        }
        ex(e);pop(acc());o<<"  cmp "<<acc()<<",0\n  je "<<label<<"\n";
    }
    void discard_result(){if(optimize>=1)pop(acc());else release(1);}
    void ex(Expr*e){
        if(!e){o<<"  xor eax,eax\n";push(is64?"rax":"eax");return;}
        if(e->k==Expr::Lit){
            if(std::holds_alternative<std::monostate>(e->v.data)){o<<"  xor eax,eax\n";push(acc());return;}
            if(auto p=std::get_if<int64_t>(&e->v.data)){o<<"  mov "<<(is64?"rax":"eax")<<", "<<*p<<"\n";push(is64?"rax":"eax");return;}
            if(auto p=std::get_if<bool>(&e->v.data)){o<<"  mov "<<acc()<<", "<<(*p?1:0)<<"\n";push(is64?"rax":"eax");return;}
            if(auto p=std::get_if<std::string>(&e->v.data)){
                // Native string literals are emitted in .rodata and passed as a
                // borrowed const char*. This makes C ABI calls such as Win32 A
                // APIs practical without pretending Jau has a native owned-string ABI.
                auto lab=intern_string(*p);
                if(is64)o<<"  lea rax, [rip+"<<lab<<"]\n";
                else o<<"  mov eax, OFFSET FLAT:"<<lab<<"\n";
                push(is64?"rax":"eax");return;
            }
            throw Error("AOT supports integer/bool and string-literal pointer values; dynamic strings/arrays remain VM-only");
        }
        if(e->k==Expr::Var){load_var(e->text);return;}
        if(e->k==Expr::Index||e->k==Expr::IndexAssign)throw Error("array indexing and indexed assignment are VM/bytecode features; native array ABI is not implemented yet");
        if(e->k==Expr::Assign){
            if(c.constants.count(e->text))throw Error("cannot assign to const: "+e->text);
            ex(e->a.get());pop(is64?"rax":"eax");
            move_value(variable_operand(e->text),acc());
            push(is64?"rax":"eax");return;
        }
        if(e->k==Expr::Unary){
            ex(e->a.get());pop(is64?"rax":"eax");
            if(e->text=="-")o<<"  neg "<<(is64?"rax":"eax")<<"\n";
            else if(e->text=="~")o<<"  not "<<(is64?"rax":"eax")<<"\n";
            else o<<"  cmp "<<(is64?"rax":"eax")<<",0\n  sete al\n  movzx eax,al\n";
            push(is64?"rax":"eax");return;
        }
        if(e->k==Expr::Binary){
            const std::string op=e->text;
            if(optimize>=3){
                if(auto folded=integer_constant(e)){o<<"  mov "<<acc()<<", "<<*folded<<"\n";push(acc());return;}
            }
            const auto* rhs=e->b&&e->b->k==Expr::Lit?std::get_if<int64_t>(&e->b->v.data):nullptr;
            if(optimize>=2&&rhs&&(*rhs>=INT32_MIN&&*rhs<=INT32_MAX)&&(op=="+"||op=="-")){
                ex(e->a.get());pop(acc());
                if(*rhs)o<<"  "<<(op=="+"?"add":"sub")<<" "<<acc()<<", "<<*rhs<<"\n";
                push(acc());return;
            }
            if(optimize>=3&&rhs&&*rhs>=INT32_MIN&&*rhs<=INT32_MAX&&(op=="&"||op=="|"||op=="^")){
                ex(e->a.get());pop(acc());
                o<<"  "<<(op=="&"?"and":op=="|"?"or":"xor")<<" "<<acc()<<", "<<*rhs<<"\n";
                push(acc());return;
            }
            if(optimize>=3&&rhs&&*rhs>=0&&*rhs<(is64?64:32)&&(op=="<<"||op==">>")){
                ex(e->a.get());pop(acc());
                if(*rhs)o<<"  "<<(op=="<<"?"shl":"sar")<<" "<<acc()<<", "<<*rhs<<"\n";
                push(acc());return;
            }
            if(optimize>=3&&rhs&&op=="*"&&*rhs>0&&(*rhs&(*rhs-1))==0){
                unsigned shift=0;for(auto n=*rhs;n>1;n>>=1)++shift;
                if(shift<(is64?64u:32u)){
                    ex(e->a.get());pop(acc());
                    if(shift)o<<"  shl "<<acc()<<", "<<shift<<"\n";
                    push(acc());return;
                }
            }
            operands_to_regs(e);
            if(op=="+")o<<"  add "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="-")o<<"  sub "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="*")o<<"  imul "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="&")o<<"  and "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="|")o<<"  or "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="^")o<<"  xor "<<(is64?"rax, rcx":"eax, ecx")<<"\n";
            else if(op=="<<")o<<"  shl "<<(is64?"rax, cl":"eax, cl")<<"\n";
            else if(op==">>")o<<"  sar "<<(is64?"rax, cl":"eax, cl")<<"\n";
            else if(op=="/"||op=="%"){if(is64)o<<"  cqo\n  idiv rcx\n";else o<<"  cdq\n  idiv ecx\n";if(op=="%")o<<"  mov "<<(is64?"rax, rdx":"eax, edx")<<"\n";}
            else if(op=="&&")o<<"  test "<<(is64?"rax, rax":"eax, eax")<<"\n  setne al\n  movzx eax,al\n  test "<<(is64?"rcx, rcx":"ecx, ecx")<<"\n  setne cl\n  and al,cl\n  movzx eax,al\n";
            else if(op=="||")o<<"  or "<<(is64?"rax, rcx":"eax, ecx")<<"\n  setne al\n  movzx eax,al\n";
            else{std::string cc=op=="=="?"e":op=="!="?"ne":op=="<"?"l":op=="<="?"le":op==">"?"g":"ge";o<<"  cmp "<<(is64?"rax, rcx":"eax, ecx")<<"\n  set"<<cc<<" al\n  movzx eax, al\n";}
            push(is64?"rax":"eax");return;
        }
        if(e->k==Expr::Call&&e->a&&e->a->k==Expr::Var){
            std::string n=e->a->text;
            if((n=="time.now_ms"||n=="clock_ms")&&e->args.empty()){emit_time_ms(false);return;}
            if((n=="time.now_ns"||n=="clock_ns")&&e->args.empty()){emit_time_ms(true);return;}
            if(n=="print"&&e->args.size()==1){
                // Literal strings are a native AOT primitive. Other string/array
                // operations still fail explicitly instead of silently miscompiling.
                if(e->args[0]&&e->args[0]->k==Expr::Lit){if(auto sv=std::get_if<std::string>(&e->args[0]->v.data)){emit_puts_literal(*sv);return;}}
                ex(e->args[0].get());pop(is64?"rax":"eax");
                if(is64){
                    if(win)o<<"  mov rdx, rax\n  lea rcx, [rip+fmt_i]\n";
                    else o<<"  mov rsi, rax\n  lea rdi, [rip+fmt_i]\n  xor eax,eax\n";
                    call64(win?"printf":"printf@PLT");
                }else{int pad=padding(2);reserve(pad);push("eax");push_offset("fmt_i");o<<"  call printf\n";release(pad+2);}
                o<<"  xor eax,eax\n";push(is64?"rax":"eax");return;
            }
            auto it=funcs.find(n);
            if(it==funcs.end()&&n.find('.')==std::string::npos&&!c.ns.empty()){std::string q=c.ns+"."+n;it=funcs.find(q);if(it!=funcs.end()){emit_named_call(q,e->args,false);return;}}
            if(it!=funcs.end()){emit_named_call(n,e->args,false);return;}
            if(externs.count(n)||has_native_symbol(n)){emit_named_call(n,e->args,true);return;}
            throw Error("AOT unknown function: "+n+" (not a Jau function, extern declaration, or discovered native object symbol)");
        }
        throw Error("AOT unsupported expression");
    }
    void st(Stmt*s){
        if(s->k==Stmt::ExprS){ex(s->expr.get());discard_result();}
        else if(s->k==Stmt::VarS){ex(s->expr.get());pop(acc());move_value(variable_operand(s->name),acc());}
        else if(s->k==Stmt::IfS){std::string el=L(),en=L();branch_false(s->cond.get(),el);for(auto&x:s->body)st(x.get());o<<"  jmp "<<en<<"\n"<<el<<":\n";for(auto&x:s->else_body)st(x.get());o<<en<<":\n";}
        else if(s->k==Stmt::WhileS){std::string a=L(),b=L();c.continues.push_back(a);c.breaks.push_back(b);o<<a<<":\n";branch_false(s->cond.get(),b);for(auto&x:s->body)st(x.get());o<<"  jmp "<<a<<"\n"<<b<<":\n";c.continues.pop_back();c.breaks.pop_back();}
        else if(s->k==Stmt::ForS){if(s->init)st(s->init.get());std::string a=L(),step=L(),b=L();c.continues.push_back(step);c.breaks.push_back(b);o<<a<<":\n";branch_false(s->cond.get(),b);for(auto&x:s->body)st(x.get());o<<step<<":\n";if(s->step){ex(s->step.get());discard_result();}o<<"  jmp "<<a<<"\n"<<b<<":\n";c.continues.pop_back();c.breaks.pop_back();}
        else if(s->k==Stmt::Block){for(auto&x:s->body)st(x.get());}
        else if(s->k==Stmt::ReturnS){if(s->expr){ex(s->expr.get());pop(is64?"rax":"eax");}else o<<"  xor eax,eax\n";o<<"  jmp "<<c.end<<"\n";}
        else if(s->k==Stmt::BreakS){if(c.breaks.empty())throw Error("break outside AOT loop");o<<"  jmp "<<c.breaks.back()<<"\n";}
        else if(s->k==Stmt::ContinueS){if(c.continues.empty())throw Error("continue outside AOT loop");o<<"  jmp "<<c.continues.back()<<"\n";}
    }
    void emit_func(Stmt*s){
        c=Ctx{};c.end=L();auto dot=s->name.rfind('.');c.ns=dot==std::string::npos?std::string():s->name.substr(0,dot);
        std::string sn=sym(s->name);o<<".globl "<<sn<<"\n"<<sn<<":\n";
        const size_t maxargs=is64?(win?4:6):256;
        if(s->params.size()>maxargs)throw Error("native function "+s->name+" exceeds C ABI argument limit");
        std::unordered_set<std::string> seen;
        for(size_t i=0;i<s->params.size();++i){
            if(!seen.insert(s->params[i]).second)throw Error("duplicate native parameter: "+s->params[i]);
            if(is64)declare(s->params[i]);else c.params[s->params[i]]=8+(int)i*4;
        }
        for(auto&x:s->body)collect(x.get());
        allocate_loop_registers(s);
        start_frame(is64?(int)s->params.size():0);
        if(is64){
            static const std::vector<std::string> wregs={"rcx","rdx","r8","r9"};
            static const std::vector<std::string> lregs={"rdi","rsi","rdx","rcx","r8","r9"};
            const auto&regs=win?wregs:lregs;
            for(size_t i=0;i<s->params.size();++i)o<<"  mov QWORD PTR [rbp-"<<slot(s->params[i])<<"], "<<regs[i]<<"\n";
        }
        initialize_registers(s);
        for(auto&x:s->body)st(x.get());
        if(c.depth!=0)throw Error("internal native stack imbalance");
        o<<"  xor eax,eax\n"<<c.end<<":\n";restore_registers();o<<"  leave\n  ret\n";
    }
    std::string peephole(std::string s)const{
        if(optimize<1)return s;
        // A push/pop pair can be replaced by a register move, with flags unchanged.
        std::istringstream input(s);std::ostringstream output;std::string line,pending;
        const std::unordered_set<std::string> regs={"rax","rcx","rdx","rdi","rsi","r8","r9","eax","ecx","edx"};
        while(std::getline(input,line)){
            if(!pending.empty()){
                std::string from=pending.substr(7);
                if(line.rfind("  pop ",0)==0&&regs.count(line.substr(6))){
                    std::string to=line.substr(6);
                    if(from!=to)output<<"  mov "<<to<<", "<<from<<"\n";
                    pending.clear();continue;
                }
                output<<pending<<"\n";pending.clear();
            }
            if(line.rfind("  push ",0)==0&&regs.count(line.substr(7)))pending=line;
            else output<<line<<"\n";
        }
        if(!pending.empty())output<<pending<<"\n";
        return output.str();
    }
public:
    AOT(std::string t,bool lib=false,int opt=0,const std::vector<std::string>&ns={}):target(std::move(t)),library(lib),optimize(opt),native_symbols(ns){
        if(optimize<0||optimize>3)throw Error("AOT optimization level must be O0 through O3");
        win=target.rfind("windows",0)==0;is64=target.find("x86_64")!=std::string::npos;
        if(target!="linux-x86_64"&&target!="linux-x86"&&target!="windows-x86_64"&&target!="windows-x86")throw Error("unknown target: "+target);
    }
    std::string gen(std::vector<std::unique_ptr<Stmt>>&ast){
        std::unordered_set<std::string> symbols;
        for(auto&s:ast)if(s->k==Stmt::FuncS){
            if(s->external){externs.insert(s->name);extern_arities[s->name]=s->params.size();}
            else{if(!symbols.insert(sym(s->name)).second)throw Error("duplicate native symbol: "+s->name);funcs[s->name]=s.get();}
        }
        // Generated assembly is a user artifact. Keep tool branding in CLI
        // stderr only; never inject it into source/object/executable output.
        o<<".intel_syntax noprefix\n.section .rodata\nfmt_i: .asciz \""<<(is64?"%lld":"%d")<<"\\n\"\n.text\n.extern printf\n.extern puts\n";
        for(auto&n:externs)o<<".extern "<<foreign_sym(n)<<"\n";
        for(auto&s:ast)if(s->k==Stmt::FuncS&&!s->external)emit_func(s.get());
        if(!library){
            // Native executable entry semantics:
            //   1) execute top-level statements once;
            //   2) if a zero-argument user func main() exists and top-level code
            //      did not explicitly call main(), invoke jau_fn_main exactly once.
            // This fixes the silent-empty-EXE regression where func main() was
            // emitted but the PE entry point never called it.
            Stmt* user_main=nullptr;auto mi=funcs.find("main");if(mi!=funcs.end())user_main=mi->second;
            if(user_main&&!user_main->params.empty())throw Error("native entry func main() must not take parameters");
            bool explicit_main=false;
            for(auto&s:ast)if(s->k==Stmt::ExprS&&s->expr&&s->expr->k==Expr::Call&&s->expr->a&&s->expr->a->k==Expr::Var&&s->expr->a->text=="main")explicit_main=true;
            c=Ctx{};c.end=L();o<<".globl main\nmain:\n";
            for(auto&s:ast)if(s->k!=Stmt::FuncS)collect(s.get());
            start_frame(0);
            for(auto&s:ast)if(s->k!=Stmt::FuncS)st(s.get());
            if(user_main&&!explicit_main){
                if(is64)call64("jau_fn_main");
                else o<<"  call jau_fn_main\n";
            }else o<<"  xor eax,eax\n";
            o<<c.end<<":\n  leave\n  ret\n";
        }
        if(!string_literals.empty()){o<<".section .rodata\n";for(auto&kv:string_literals)o<<kv.first<<": .asciz \""<<asm_string(kv.second)<<"\"\n";}
        return peephole(o.str());
    }
};
#include "jau_native_ir.inc"
#include "jau_jir2.inc"
#include "jau_portable_build.inc"
Result emit_c_header(const std::string& input,const std::string& output,const std::string& target,const CompileOptions& options){
    try{
        auto ast=parse_file(input,options);AOT check(target,true,0,options.native_symbols);check.gen(ast);
        bool x64=target.find("x86_64")!=std::string::npos;
        std::ostringstream h;
        h<<"#pragma once\n#include <stdint.h>\n#if INTPTR_MAX != "<<(x64?"INT64_MAX":"INT32_MAX")<<"\n#error Jau target word size mismatch\n#endif\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n";
        for(auto& s:ast)if(s->k==Stmt::FuncS&&!s->external){
            std::string name=s->name;
            for(char& c:name)if(!std::isalnum((unsigned char)c)&&c!='_')c='_';
            h<<"intptr_t jau_fn_"<<name<<"(";
            if(s->params.empty())h<<"void";
            for(size_t i=0;i<s->params.size();++i){if(i)h<<", ";h<<"intptr_t";}
            h<<");\n";
        }
        h<<"#ifdef __cplusplus\n}\n#endif\n";
        write_text(output,h.str());return {true,"C ABI header emitted: "+output};
    }catch(const std::exception& e){return {false,e.what()};}
}
Result compile_file(const std::string&input,const std::string&output,const CompileOptions&o){try{auto p=compile_program(input,o);save(p,output);return {true,"built "+output};}catch(const std::exception&e){return {false,e.what()};}}
Result run_source(const std::string&input,const CompileOptions&o,const std::vector<std::string>&args){try{g_runtime_args=args;VM vm(compile_program(input,o),o.debug);vm.run();return {true,""};}catch(const std::exception&e){return {false,e.what()};}}
Result run_bytecode(const std::string&input,const std::vector<std::string>&args){try{g_runtime_args=args;VM vm(load(input));vm.run();return {true,""};}catch(const std::exception&e){return {false,e.what()};}}
Result emit_assembly(const std::string&input,const std::string&output,const std::string&target,const CompileOptions&o){try{auto ast=parse_file(input,o);AOT a(target,o.library_mode,o.optimize,o.native_symbols);write_text(output,a.gen(ast));return {true,"assembly emitted: "+output+" ("+target+", AOT/O"+std::to_string(o.optimize)+")"};}catch(const std::exception&e){return {false,e.what()};}}
static bool shared_export_ident(const std::string&s){if(s.empty()||!(std::isalpha((unsigned char)s[0])||s[0]=='_'))return false;for(char c:s)if(!(std::isalnum((unsigned char)c)||c=='_'))return false;return true;}
static void append_shared_export_aliases(const fs::path&asm_path,const CompileOptions&o){if(!o.shared)return;std::ofstream f(asm_path,std::ios::app);if(!f)throw Error("cannot append shared export aliases");for(auto&spec:o.exports){auto q=spec.find('=');std::string pub=q==std::string::npos?spec:spec.substr(0,q),in=q==std::string::npos?spec:spec.substr(q+1);if(!shared_export_ident(pub)||!shared_export_ident(in))throw Error("--export expects identifier or public=internal identifiers");std::string target=in.rfind("jau_fn_",0)==0?in:"jau_fn_"+in;if(pub!=target)f<<"\n.globl "<<pub<<"\n.set "<<pub<<","<<target<<"\n";}}
Result native_build(const std::string&input,const std::string&output,const std::string&target,const CompileOptions&o){try{
    auto tmp=fs::temp_directory_path()/"jau_native.s";auto r=emit_assembly(input,tmp.string(),target,o);if(!r.ok)return r;append_shared_export_aliases(tmp,o);
    bool cpp=false;for(auto&x:o.native_inputs){auto e=lower_copy(fs::path(x).extension().string());if(e==".cpp"||e==".cxx"||e==".cc"||e==".c++")cpp=true;}
    std::string cc;
    if(target=="linux-x86_64")cc=(cpp?"c++":"cc")+std::string(o.shared?" -shared -fPIC ":" -no-pie ")+shell_quote(tmp.string());
    else if(target=="linux-x86")cc=(cpp?"c++":"cc")+std::string(o.shared?" -m32 -shared -fPIC ":" -m32 -no-pie ")+shell_quote(tmp.string());
    else if(target=="windows-x86_64")cc=(cpp?"x86_64-w64-mingw32-g++":"x86_64-w64-mingw32-gcc")+std::string(" -no-pie ")+shell_quote(tmp.string());
    else if(target=="windows-x86")cc=(cpp?"i686-w64-mingw32-g++":"i686-w64-mingw32-gcc")+std::string(" -no-pie ")+shell_quote(tmp.string());
    else return {false,"unknown target: "+target};
    for(auto&x:o.native_inputs)cc+=" "+shell_quote(x);
    // Linux uses the host/system linker for final ELF generation. Logical
    // library names become -lfoo; explicit .a/.so paths are passed verbatim.
    for(auto lib:o.system_libs){
        auto ext=lower_copy(fs::path(lib).extension().string());
        if(fs::exists(lib)||ext==".a"||ext==".so"||ext==".dylib")cc+=" "+shell_quote(lib);
        else{
            if(lib.rfind("lib",0)==0)lib=lib.substr(3);
            auto q=lib.find('.');if(q!=std::string::npos)lib=lib.substr(0,q);
            cc+=" -l"+lib;
        }
    }
    std::string final_out=output;if(target.rfind("windows-",0)==0&&lower_copy(fs::path(final_out).extension().string())!=".exe")final_out+=".exe";
    cc+=" -o "+shell_quote(final_out);
    int rc=std::system(cc.c_str());if(rc!=0)return {false,"native linker failed; install the target C/C++ toolchain. command: "+cc};return {true,"native executable built: "+final_out};
}catch(const std::exception&e){return {false,e.what()};}}
Result bundle_executable(const std::string&input,const std::string&output,const std::string&runtime_path,const CompileOptions&o){try{
    fs::path tmp=fs::temp_directory_path()/("jau_bundle_"+std::to_string(fnv1a64(input))+".jbc");auto r=compile_file(input,tmp.string(),o);if(!r.ok)return r;
    std::ifstream runtime(runtime_path,std::ios::binary),bc(tmp,std::ios::binary);if(!runtime)throw Error("cannot open runtime: "+runtime_path);if(!bc)throw Error("cannot open temporary bytecode");
    std::ofstream out(output,std::ios::binary);if(!out)throw Error("cannot write bundle: "+output);out<<runtime.rdbuf();std::streampos before=out.tellp();out<<bc.rdbuf();uint64_t n=(uint64_t)((std::streampos)out.tellp()-before);out.write((char*)&n,8);out.write("JAUEXEC1",8);out.close();
#ifndef _WIN32
    fs::permissions(output,fs::perms::owner_exec|fs::perms::group_exec|fs::perms::others_exec,fs::perm_options::add);
#endif
    std::error_code ec;fs::remove(tmp,ec);return {true,"standalone executable built: "+output};
}catch(const std::exception&e){return {false,e.what()};}}
Result run_embedded_executable(const std::string&exe,const std::vector<std::string>&args){try{
    std::ifstream in(exe,std::ios::binary);if(!in)throw Error("cannot open executable");in.seekg(0,std::ios::end);auto end=in.tellg();if(end<(std::streamoff)16)throw Error("no embedded Jau payload");in.seekg(end-(std::streamoff)16);uint64_t n=0;char magic[8];in.read((char*)&n,8);in.read(magic,8);if(std::memcmp(magic,"JAUEXEC1",8))throw Error("no embedded Jau payload");if(n>(uint64_t)(end-(std::streamoff)16))throw Error("corrupt embedded payload");in.seekg(end-(std::streamoff)16-(std::streamoff)n);std::vector<char> data((size_t)n);in.read(data.data(),(std::streamsize)n);
    fs::path tmp=fs::temp_directory_path()/("jau_embedded_"+std::to_string(fnv1a64(exe))+".jbc");{std::ofstream o2(tmp,std::ios::binary);o2.write(data.data(),(std::streamsize)data.size());}auto rr=run_bytecode(tmp.string(),args);std::error_code ec;fs::remove(tmp,ec);return rr;
}catch(const std::exception&e){return {false,e.what()};}}
std::string version(){return "0.9.0";}
std::string copyright_notice(){return "DeathAmir Jau @ DeathAmir 2026 (C)";}
}