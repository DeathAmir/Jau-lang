extern "C" {
    fn jau_fn_add(a: isize, b: isize) -> isize;
    fn jau_fn_kernel(n: isize, seed: isize) -> isize;
}
fn main() {
    let mut x = 17isize;
    for i in 0..1000isize {
        x = (x * 32 + i) & 1048575;
        x ^= x >> 3;
    }
    // SAFETY: the matched target's C ABI takes only signed machine words.
    unsafe {
        assert_eq!(jau_fn_add(19, 23), 42);
        assert_eq!(jau_fn_kernel(1000, 17), x);
    }
}
