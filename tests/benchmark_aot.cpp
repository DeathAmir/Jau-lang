#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>

#ifdef JAU_REFERENCE
static intptr_t kernel(intptr_t n,intptr_t seed) {
    intptr_t x=seed;
    for(intptr_t i=0;i<n;++i){
        x=(x*32+i)&1048575;
        x^=x>>3;
    }
    return x;
}
#else
#include "jau_abi.h"
#define kernel jau_fn_kernel
#endif

int main(int argc,char** argv){
    if(argc!=2)return 2;
    const auto n=static_cast<intptr_t>(std::strtoll(argv[1],nullptr,10));
    if(n<=0||n>500000000)return 2;
    auto start=std::chrono::steady_clock::now();
    auto result=kernel(n,17);
    auto end=std::chrono::steady_clock::now();
    std::cout<<result<<" "<<std::chrono::duration<double,std::milli>(end-start).count()<<"\n";
}
