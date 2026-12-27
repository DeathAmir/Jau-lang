// JIR1: versioned target-neutral structured native IR. No embedded source or
// architecture-specific instructions; the AOT lowerer consumes the same nodes.
namespace native_ir {
constexpr size_t max_file = 8 * 1024 * 1024;
constexpr size_t max_nodes = 100000;
constexpr unsigned max_depth = 128;
static const std::unordered_set<std::string> binary_ops={
    "+","-","*","/","%","&","|","^","<<",">>","&&","||","==","!=","<","<=",">",">="
};
static bool ident(const std::string& n){
    if(n.empty()||n.size()>256)return false;
    bool first=true;
    for(unsigned char c:n){
        if(c=='.'){if(first)return false;first=true;continue;}
        if(first){if(!std::isalpha(c)&&c!='_')return false;first=false;}
        else if(!std::isalnum(c)&&c!='_')return false;
    }
    return !first;
}
struct Writer {
    std::ostream& out;
    size_t nodes=0;
    void guard(unsigned d){if(d>max_depth||++nodes>max_nodes)throw Error("JIR complexity limit exceeded");}
    void name(const std::string& n){if(!ident(n))throw Error("invalid JIR identifier");out<<std::quoted(n)<<' ';}
    void expr(const Expr* e,unsigned d){
        guard(d);if(!e)throw Error("missing JIR expression");
        switch(e->k){
        case Expr::Lit:
            if(auto p=std::get_if<int64_t>(&e->v.data))out<<"i "<<*p;
            else if(auto p=std::get_if<bool>(&e->v.data))out<<"b "<<(*p?1:0);
            else if(auto p=std::get_if<std::string>(&e->v.data))out<<"s "<<std::quoted(*p);
            else if(std::holds_alternative<std::monostate>(e->v.data))out<<"nil";
            else throw Error("JIR supports native integer, bool and literal string values only");
            out<<' ';break;
        case Expr::Var:out<<"get ";name(e->text);break;
        case Expr::Assign:out<<"set ";name(e->text);expr(e->a.get(),d+1);break;
        case Expr::Unary:
            out<<"un "<<std::quoted(e->text)<<' ';expr(e->a.get(),d+1);break;
        case Expr::Binary:
            out<<"bin "<<std::quoted(e->text)<<' ';expr(e->a.get(),d+1);expr(e->b.get(),d+1);break;
        case Expr::Call:
            if(!e->a||e->a->k!=Expr::Var)throw Error("JIR requires named calls");
            out<<"invoke ";name(e->a->text);out<<e->args.size()<<' ';
            for(auto& a:e->args)expr(a.get(),d+1);break;
        default:throw Error("JIR does not support native arrays or indexed objects");
        }
    }
    void block(const std::vector<std::unique_ptr<Stmt>>& b,unsigned d){
        out<<b.size()<<'\n';for(auto& x:b)stmt(x.get(),d);
    }
    void stmt(const Stmt* s,unsigned d){
        guard(d);if(!s)throw Error("missing JIR statement");
        switch(s->k){
        case Stmt::ExprS:out<<"eval ";expr(s->expr.get(),d+1);break;
        case Stmt::VarS:out<<(s->constant?"const ":"local ");name(s->name);expr(s->expr.get(),d+1);break;
        case Stmt::Block:out<<"scope ";block(s->body,d+1);break;
        case Stmt::IfS:out<<"branch ";expr(s->cond.get(),d+1);block(s->body,d+1);block(s->else_body,d+1);break;
        case Stmt::WhileS:out<<"loop ";expr(s->cond.get(),d+1);block(s->body,d+1);break;
        case Stmt::ForS:
            out<<"repeat "<<(s->init?1:0)<<' ';if(s->init)stmt(s->init.get(),d+1);
            expr(s->cond.get(),d+1);out<<(s->step?1:0)<<' ';if(s->step)expr(s->step.get(),d+1);
            block(s->body,d+1);break;
        case Stmt::ReturnS:out<<"ret "<<(s->expr?1:0)<<' ';if(s->expr)expr(s->expr.get(),d+1);break;
        case Stmt::BreakS:out<<"break ";break;
        case Stmt::ContinueS:out<<"next ";break;
        case Stmt::FuncS:
            if(d)throw Error("nested native IR functions are not supported");
            out<<(s->external?"foreign ":"proc ");name(s->name);out<<s->params.size()<<' ';
            for(auto& p:s->params)name(p);
            if(!s->external)block(s->body,d+1);break;
        }
        out<<'\n';
    }
};
struct Reader {
    std::istream& in;
    size_t nodes=0;
    [[noreturn]] void fail(const char* msg)const{throw Error(std::string("invalid JIR: ")+msg);}
    void guard(unsigned d){if(d>max_depth||++nodes>max_nodes)fail("complexity limit exceeded");}
    std::string token(){std::string t;if(!(in>>t))fail("unexpected end");return t;}
    int64_t integer(){auto t=token();size_t used=0;int64_t n;try{n=std::stoll(t,&used,10);}catch(...){fail("invalid integer");}if(used!=t.size())fail("invalid integer");return n;}
    size_t count(){auto n=integer();if(n<0||n>(int64_t)max_nodes)fail("invalid count");return (size_t)n;}
    bool flag(){auto n=integer();if(n!=0&&n!=1)fail("invalid flag");return n!=0;}
    std::string quoted(){
        in>>std::ws;if(in.peek()!='"')fail("expected quoted field");
        std::string v;if(!(in>>std::quoted(v)))fail("unterminated quoted field");return v;
    }
    std::string name(){auto v=quoted();if(!ident(v))fail("invalid identifier");return v;}
    std::unique_ptr<Expr> expr(unsigned d){
        guard(d);auto e=std::make_unique<Expr>();auto op=token();
        if(op=="i"){e->k=Expr::Lit;e->v=integer();}
        else if(op=="b"){e->k=Expr::Lit;e->v=flag();}
        else if(op=="nil"){e->k=Expr::Lit;}
        else if(op=="s"){e->k=Expr::Lit;e->v=quoted();}
        else if(op=="get"){e->k=Expr::Var;e->text=name();}
        else if(op=="set"){e->k=Expr::Assign;e->text=name();e->a=expr(d+1);}
        else if(op=="un"){
            e->k=Expr::Unary;e->text=quoted();
            if(e->text!="-"&&e->text!="~"&&e->text!="!")fail("unknown unary instruction");
            e->a=expr(d+1);
        }else if(op=="bin"){
            e->k=Expr::Binary;e->text=quoted();if(!binary_ops.count(e->text))fail("unknown binary instruction");
            e->a=expr(d+1);e->b=expr(d+1);
        }else if(op=="invoke"){
            e->k=Expr::Call;e->a=std::make_unique<Expr>();e->a->k=Expr::Var;e->a->text=name();
            auto n=count();if(n>256)fail("too many arguments");for(size_t i=0;i<n;++i)e->args.push_back(expr(d+1));
        }else fail("unknown expression instruction");
        return e;
    }
    std::vector<std::unique_ptr<Stmt>> block(unsigned d){
        auto n=count();std::vector<std::unique_ptr<Stmt>> b;
        for(size_t i=0;i<n;++i)b.push_back(stmt(d));return b;
    }
    std::unique_ptr<Stmt> stmt(unsigned d){
        guard(d);auto s=std::make_unique<Stmt>();auto op=token();
        if(op=="eval"){s->k=Stmt::ExprS;s->expr=expr(d+1);}
        else if(op=="local"||op=="const"){s->k=Stmt::VarS;s->constant=op=="const";s->name=name();s->expr=expr(d+1);}
        else if(op=="scope"){s->k=Stmt::Block;s->body=block(d+1);}
        else if(op=="branch"){s->k=Stmt::IfS;s->cond=expr(d+1);s->body=block(d+1);s->else_body=block(d+1);}
        else if(op=="loop"){s->k=Stmt::WhileS;s->cond=expr(d+1);s->body=block(d+1);}
        else if(op=="repeat"){
            s->k=Stmt::ForS;if(flag()){s->init=stmt(d+1);if(s->init->k!=Stmt::VarS&&s->init->k!=Stmt::ExprS)fail("invalid loop initializer");}
            s->cond=expr(d+1);if(flag())s->step=expr(d+1);s->body=block(d+1);
        }else if(op=="ret"){s->k=Stmt::ReturnS;if(flag())s->expr=expr(d+1);}
        else if(op=="break"){s->k=Stmt::BreakS;}
        else if(op=="next"){s->k=Stmt::ContinueS;}
        else if(op=="proc"||op=="foreign"){
            if(d)fail("nested function");s->k=Stmt::FuncS;s->external=op=="foreign";s->name=name();
            auto n=count();if(n>256)fail("too many parameters");for(size_t i=0;i<n;++i)s->params.push_back(name());
            if(!s->external)s->body=block(d+1);
        }else fail("unknown statement instruction");
        return s;
    }
};
} // namespace native_ir

Result emit_native_ir(const std::string& input,const std::string& output,const CompileOptions& options){
    try{
        auto ast=parse_file(input,options);std::ostringstream out;
        out<<"JIR1 "<<(options.library_mode?"library":"program")<<'\n';
        native_ir::Writer writer{out};writer.block(ast,0);
        auto data=out.str();if(data.size()>native_ir::max_file)throw Error("JIR file size limit exceeded");
        write_text(output,data);return {true,"native IR emitted: "+output};
    }catch(const std::exception& e){return {false,e.what()};}
}

Result lower_native_ir(const std::string& input,const std::string& target,int optimize,std::string& assembly){
    try{
        if(fs::file_size(input)>native_ir::max_file)throw Error("JIR file size limit exceeded");
        std::ifstream in(input,std::ios::binary);if(!in)throw Error("cannot open JIR input");
        native_ir::Reader reader{in};
        if(reader.token()!="JIR1")throw Error("unsupported JIR format");
        auto mode=reader.token();if(mode!="library"&&mode!="program")throw Error("invalid JIR mode");
        auto ast=reader.block(0);in>>std::ws;if(in.peek()!=std::char_traits<char>::eof())throw Error("trailing JIR instructions");
        AOT a(target,mode=="library",optimize);assembly=a.gen(ast);return {true,""};
    }catch(const std::exception& e){return {false,e.what()};}
}
