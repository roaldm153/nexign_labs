#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

struct Particle {
    float x, y, z;
    float vx, vy, vz;
    std::uint32_t color;
};

template <typename F>
double time_ms(F step) {
    using Clock = std::chrono::steady_clock;
    auto start = Clock::now();
    step();
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

int main() {
    constexpr int n = 10'000'000;
    std::vector<Particle> particles(n);
    std::vector<float> x(n), y(n), z(n), vx(n), vy(n), vz(n);
    std::vector<std::uint32_t> color(n);
    for (int i = 0; i < n; ++i) {
        x[i] = y[i] = z[i] = static_cast<float>(i % 128);
        vx[i] = 1;
        vy[i] = 2;
        vz[i] = 3;
        color[i] = 0xff00ff;
        particles[i] = {x[i], y[i], z[i], vx[i], vy[i], vz[i], color[i]};
    }

    auto aos = [&] {
        for (auto& p : particles) {
            p.x += p.vx;
            p.y += p.vy;
            p.z += p.vz;
        }
    };
    auto soa = [&] {
        for (int i = 0; i < n; ++i) {
            x[i] += vx[i];
            y[i] += vy[i];
            z[i] += vz[i];
        }
    };

    std::printf("sizeof(Particle) = %zu\nrun  AoS ms  SoA ms\n", sizeof(Particle));
    for (int run = 1; run <= 5; ++run) {
        double aos_ms, soa_ms;
        if (run % 2 == 1) {
            aos_ms = time_ms(aos);
            soa_ms = time_ms(soa);
        } else {
            soa_ms = time_ms(soa);
            aos_ms = time_ms(aos);
        }
        std::printf("%3d  %6.2f  %6.2f\n", run, aos_ms, soa_ms);
    }

    for (int i = 0; i < n; ++i) {
        const auto& p = particles[i];
        if (p.x != x[i] || p.y != y[i] || p.z != z[i]) {
            std::fprintf(stderr, "particle %d: AoS=(%g, %g, %g), SoA=(%g, %g, %g)\n",
                         i, p.x, p.y, p.z, x[i], y[i], z[i]);
            return 1;
        }
    }
    std::printf("all %d particles match\n", n);
}
