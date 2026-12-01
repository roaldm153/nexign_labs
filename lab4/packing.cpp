#include <cstdio>

struct Mixed {
    char a;
    int b;
    char c;
    double d;
    short e;
};

struct __attribute__((packed)) Packed {
    char a;
    int b;
    char c;
    double d;
    short e;
};

int main() {
    alignas(int) Packed p{};
    int* b = &p.b;
    std::printf("Mixed = %zu, Packed = %zu\n", sizeof(Mixed), sizeof(Packed));
    std::printf("&p = %p, &p.b = %p\n", static_cast<void*>(&p), static_cast<void*>(b));
}
