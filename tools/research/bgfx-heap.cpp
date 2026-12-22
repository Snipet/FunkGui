#include <bgfx/bgfx.h>
#include <bx/allocator.h>
#include <X11/Xlib.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unistd.h>
#include <sys/mman.h>
#include <vector>
struct A : bx::AllocatorI {   // every block its own mapping, so residency is exact
    struct B { size_t n, map; std::string at; }; std::map<void*, B> live; std::mutex m;
    void* realloc(void* p, size_t n, size_t, const char* f, uint32_t l) override {
        std::lock_guard<std::mutex> g(m);
        if (n == 0) { if (p) { auto it = live.find(p); munmap(p, it->second.map); live.erase(it); } return nullptr; }
        size_t map = (n + 4095) & ~size_t(4095); void* q = mmap(nullptr, map, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        const char* s = f ? strrchr(f, '/') : nullptr; live[q] = { n, map, std::string(s ? s + 1 : "?") + ":" + std::to_string(l) };
        if (p) { auto it = live.find(p); memcpy(q, p, std::min(n, it->second.n)); munmap(p, it->second.map); live.erase(it); }
        return q; }
    void report(bool rows) { size_t c = 0, r = 0; std::map<std::string, std::pair<size_t, size_t>> by;
        for (auto& [p, b] : live) { std::vector<unsigned char> v(b.map / 4096); mincore(p, b.map, v.data()); size_t k = 0; for (auto x : v) k += (x & 1) * 4096; c += b.n; r += k; by[b.at].first += b.n; by[b.at].second += k; }
        printf("bgfx heap: committed %.1f MiB, touched %.1f MiB", c / 1048576.0, r / 1048576.0);
        if (rows) for (auto& [a, x] : by) if (x.first > 200000) printf("\n    %-22s %7.2f MiB, touched %6.2f", a.c_str(), x.first / 1048576.0, x.second / 1048576.0); }
};
static size_t rss(const char* key) { FILE* f = fopen("/proc/self/smaps_rollup", "r"); char l[256]; size_t v = 0; while (fgets(l, 256, f)) if (!strncmp(l, key, strlen(key))) v = strtoul(l + strlen(key), nullptr, 10); fclose(f); return v; }
int main(int c, char** v) {
    auto opt = [&](const char* k, uint32_t d) { for (int i = 1; i + 1 < c; i += 2) if (!strcmp(v[i], k)) return uint32_t(strtoul(v[i + 1], nullptr, 10)); return d; };
    static A a; Display* d = XOpenDisplay(nullptr); if (!d) return 2;
    Window w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1280, 800, 0, 0, 0); XMapWindow(d, w); XSync(d, False);
    const size_t before = rss("Private_Dirty:");
    bgfx::renderFrame(); bgfx::Init i; i.type = bgfx::RendererType::Vulkan; i.fallback = false; i.platformData.ndt = d; i.platformData.nwh = reinterpret_cast<void*>(w);
    i.resolution.width = 1280; i.resolution.height = 800; i.resolution.reset = BGFX_RESET_FLIP_AFTER_RENDER;
    auto& l = i.limits; l.numDrawCalls = opt("draws", l.numDrawCalls); l.numDrawCallPeakFrames = opt("peak", 0); l.maxEncoders = uint16_t(opt("enc", l.maxEncoders)); l.minUniformBufferSize = opt("uni", l.minUniformBufferSize);
    l.maxTransientVbSize = opt("tvb", 32u << 20); l.maxTransientIbSize = opt("tib", l.maxTransientIbSize); if (opt("nodepth", 0)) i.resolution.formatDepthStencil = bgfx::TextureFormat::UnknownDepth;
    i.allocator = &a; if (!bgfx::init(i)) { puts("init failed"); return 1; }
    bgfx::setViewClear(0, BGFX_CLEAR_COLOR, 0x202020ff); bgfx::setViewRect(0, 0, 0, 1280, 800);
    bgfx::VertexLayout vl; vl.begin().add(bgfx::Attrib::Position, 4, bgfx::AttribType::Float).end();
    for (int f = 0; f < 60; ++f) { bgfx::touch(0); bgfx::TransientVertexBuffer t; bgfx::allocTransientVertexBuffer(&t, 5000, vl); memset(t.data, 1, t.size); bgfx::frame(); }
    a.report(opt("rows", 0)); printf("\n  process private dirty: +%.1f MiB over before init\n", (rss("Private_Dirty:") - before) / 1024.0); fflush(stdout); _exit(0);
}
