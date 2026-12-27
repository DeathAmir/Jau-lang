#include <mutex>
namespace jau {
struct NativeContext {
    std::vector<Value> globals;
    RuntimeBuiltins builtins;
    unsigned depth=0;
    explicit NativeContext(size_t n):globals(n){}
    struct Guard {
        NativeContext& c;
        explicit Guard(NativeContext& v):c(v){if(c.depth>=512)throw Error("native recursion limit");++c.depth;}
        ~Guard(){--c.depth;}
    };
};
static Value take(std::vector<Value>& s){if(s.empty())throw Error("native operand underflow");auto v=std::move(s.back());s.pop_back();return v;}
static Value& peek(std::vector<Value>& s){if(s.empty())throw Error("native operand underflow");return s.back();}
static std::vector<Value> take_args(std::vector<Value>& s,size_t n){if(n>s.size())throw Error("native argument underflow");std::vector<Value> v(n);for(size_t i=n;i>0;--i)v[i-1]=take(s);return v;}
static bool native_eq(const Value&a,const Value&b){if(is_num(a)&&is_num(b))return as_double(a)==as_double(b);return a.str()==b.str();}
static Value native_div(const Value&a,const Value&b){double d=as_double(b);if(d==0)throw Error("division by zero");return as_double(a)/d;}
static Value native_mod(const Value&a,const Value&b){auto d=as_int(b),n=as_int(a);if(!d)throw Error("division by zero");return n==INT64_MIN&&d==-1?int64_t(0):n%d;}
static Value native_shift(const Value&a,const Value&b,bool right){auto n=as_int(a),k=as_int(b);if(k<0||k>=64)throw Error("invalid shift count");if(!right)return signed_bits(uint64_t(n)<<k);auto bits=uint64_t(n)>>k;if(n<0&&k)bits|=~uint64_t(0)<<(64-k);return signed_bits(bits);}
static Value native_index(const Value&a,const Value&b){auto v=std::get_if<ArrayPtr>(&a.data);auto i=as_int(b);if(!v||!*v||i<0||(uint64_t)i>=(*v)->size())throw Error("array index out of range");return (*v)->at((size_t)i);}
static Value native_set(const Value&a,const Value&b,const Value&x){auto v=std::get_if<ArrayPtr>(&a.data);auto i=as_int(b);if(!v||!*v||i<0||(uint64_t)i>=(*v)->size())throw Error("array index out of range");(*v)->at((size_t)i)=x;return x;}
static intptr_t native_word(const Value& v){
    if(auto p=std::get_if<bool>(&v.data))return *p?1:0;
    if(auto p=std::get_if<std::string>(&v.data))return reinterpret_cast<intptr_t>(p->c_str());
    if(std::holds_alternative<std::monostate>(v.data))return 0;
    auto n=as_int(v);if(n<INTPTR_MIN||n>INTPTR_MAX)throw Error("foreign machine-word range");return (intptr_t)n;
}
}
