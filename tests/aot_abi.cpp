#include "jau_abi.h"
#include <cstdint>
int main() {
    intptr_t x=17;
    for(intptr_t i=0;i<1000;++i){
        x=(x*32+i)&1048575;
        x^=x>>3;
    }
    return jau_fn_add(19,23)==42 && jau_fn_kernel(1000,17)==x ? 0:1;
}
