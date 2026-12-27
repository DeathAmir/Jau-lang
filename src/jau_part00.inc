#include "jau/jau.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <array>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <regex>
#include <random>
#include <thread>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <system_error>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;
namespace jau {

static std::vector<std::string> g_runtime_args;

#ifdef JAU_HAVE_ASM_FASTOPS
extern "C" long long jau_fast_add_i64(long long, long long);
extern "C" long long jau_fast_sub_i64(long long, long long);
extern "C" long long jau_fast_mul_i64(long long, long long);
#endif

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

struct Value;
using Array = std::vector<Value>;
using ArrayPtr = std::shared_ptr<Array>;
using ValueData = std::variant<std::monostate, int64_t, double, bool, std::string, ArrayPtr>;
struct Value {
    ValueData data;
    Value() = default;
    template<class T> Value(T v) : data(std::move(v)) {}
    bool truthy() const {
        if (std::holds_alternative<std::monostate>(data)) return false;
        if (auto p = std::get_if<bool>(&data)) return *p;
        if (auto p = std::get_if<int64_t>(&data)) return *p != 0;
        if (auto p = std::get_if<double>(&data)) return *p != 0.0;
        if (auto p = std::get_if<std::string>(&data)) return !p->empty();
        if (auto p = std::get_if<ArrayPtr>(&data)) return *p && !(*p)->empty();
        return false;
    }
    std::string str() const {
        if (std::holds_alternative<std::monostate>(data)) return "null";
        if (auto p = std::get_if<bool>(&data)) return *p ? "true" : "false";
        if (auto p = std::get_if<int64_t>(&data)) return std::to_string(*p);
        if (auto p = std::get_if<double>(&data)) { std::ostringstream o; o << std::setprecision(15) << *p; return o.str(); }
        if (auto p = std::get_if<std::string>(&data)) return *p;
        if (auto p = std::get_if<ArrayPtr>(&data)) { std::string out="["; if(*p){for(size_t i=0;i<(*p)->size();++i){if(i)out+=", ";out+=(*p)->at(i).str();}} return out+"]"; }
        return "null";
    }
};

static bool is_num(const Value& v) { return std::holds_alternative<int64_t>(v.data) || std::holds_alternative<double>(v.data); }
static double as_double(const Value& v) { if (auto p=std::get_if<double>(&v.data)) return *p; if (auto p=std::get_if<int64_t>(&v.data)) return (double)*p; throw Error("expected number"); }
static int64_t as_int(const Value& v) {
    if(auto p=std::get_if<int64_t>(&v.data))return *p;
    if(auto p=std::get_if<double>(&v.data)){
        if(!std::isfinite(*p)||*p < -9223372036854775808.0||*p >= 9223372036854775808.0)throw Error("integer conversion out of range");
        return (int64_t)*p;
    }
    throw Error("expected integer");
}
static int64_t signed_bits(uint64_t u){int64_t v;std::memcpy(&v,&u,sizeof(v));return v;}
static int64_t wrapped_neg(int64_t v){return signed_bits(uint64_t(0)-uint64_t(v));}

static Value addv(const Value&a,const Value&b){
    if (std::holds_alternative<std::string>(a.data) || std::holds_alternative<std::string>(b.data)) return a.str()+b.str();
    if (std::holds_alternative<int64_t>(a.data)&&std::holds_alternative<int64_t>(b.data)) {
#ifdef JAU_HAVE_ASM_FASTOPS
        return (int64_t)jau_fast_add_i64(std::get<int64_t>(a.data),std::get<int64_t>(b.data));
#else
        return signed_bits(uint64_t(std::get<int64_t>(a.data))+uint64_t(std::get<int64_t>(b.data)));
#endif
    }
    return as_double(a)+as_double(b);
}
static Value subv(const Value&a,const Value&b){
    if (std::holds_alternative<int64_t>(a.data)&&std::holds_alternative<int64_t>(b.data)) {
#ifdef JAU_HAVE_ASM_FASTOPS
        return (int64_t)jau_fast_sub_i64(std::get<int64_t>(a.data),std::get<int64_t>(b.data));
#else
        return signed_bits(uint64_t(std::get<int64_t>(a.data))-uint64_t(std::get<int64_t>(b.data)));
#endif
    }
    return as_double(a)-as_double(b);
}
static Value mulv(const Value&a,const Value&b){
    if (std::holds_alternative<int64_t>(a.data)&&std::holds_alternative<int64_t>(b.data)) {
#ifdef JAU_HAVE_ASM_FASTOPS
        return (int64_t)jau_fast_mul_i64(std::get<int64_t>(a.data),std::get<int64_t>(b.data));
#else
        return signed_bits(uint64_t(std::get<int64_t>(a.data))*uint64_t(std::get<int64_t>(b.data)));
#endif
    }