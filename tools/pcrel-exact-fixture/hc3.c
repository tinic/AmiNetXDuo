static int __attribute__((noinline)) helper(int a) { return (a ^ 0x55) * 7 + a / 3; }
int sink;
int __attribute__((noinline, section(".text.hot"))) unused_hot(int a) { sink++; return helper(a); }
int main(int argc, char **argv) { (void)argv; return helper(argc); }
