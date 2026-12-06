// X2 research mode for Kinoko (ISOLATED BRANCH obl-x2-import-feasibility; observation/experiment only, no physics change).
// Question: is a MINIMAL set of explicitly identified heap regions, imported from the state at race row R into memory that is otherwise the
// freshly-initialised state at GO, enough for a byte-exact continuation? (baseline = the same ghost replayed uninterrupted)
// It is NOT a restoration engine. Uses the existing host Context only to hold memory images; `#define private public` is used to read them.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <unordered_map>
#include <array>
#include <memory>
#include <optional>
#include <iomanip>
#include <sstream>
#include <filesystem>
#include <bit>
#include <cmath>
#include <cstddef>
#define private public
#define protected public
#include <Common.hh>
#include <egg/core/Heap.hh>
#include <egg/core/ExpHeap.hh>
#include <egg/core/SceneManager.hh>
#include <abstract/memory/ExpHeap.hh>
#include <game/kart/KartObjectManager.hh>
#include <game/kart/KartObject.hh>
#include <game/system/RaceManager.hh>
#include "host/Context.hh"
#include "host/KX2System.hh"
#undef private
#undef protected

extern "C" char __executable_start;

namespace Kinoko {
using namespace Abstract::Memory;
// Kinoko overrides global operator new with an EGG heap inside the 16 MB image that Context overwrites: every host-side container here must use malloc.
template <class T> struct MA {
    using value_type = T;
    MA() = default;
    template <class U> MA(const MA<U> &) {}
    T *allocate(size_t n) { return static_cast<T *>(malloc(n * sizeof(T))); }
    void deallocate(T *p, size_t) { free(p); }
    template <class U> bool operator==(const MA<U> &) const { return true; }
};
template <class T> using V = std::vector<T, MA<T>>;
using Ctx = Host::Context;
// FINDING (x2): Host::Context::Context() never captures m_statics.m_rootHeap or m_heapOptionFlg, yet SetActiveContext() writes both back (null rootHeap -> crash on the next activation).
// Captured here from the live statics so the experiment can switch images; the base class is left unmodified.
static Ctx *newCtx() { Ctx *c = new (malloc(sizeof(Ctx))) Ctx(); c->m_statics.m_rootHeap = EGG::SceneManager::s_rootHeap; c->m_statics.m_heapOptionFlg = EGG::SceneManager::s_heapOptionFlg; return c; }
using Row = std::array<f32, Host::STATE_ROW_FLOATS>;

namespace {
struct Unit {
    u32 off, len;
    const char *kind, *heap;
    u64 first8;
    const char *owner;
};
struct Blk { u32 start, size; const char *heap; };

static std::pair<MEMiHeapHead *, const char *> g_names[256]; static int g_nn = 0;
static const char *nameOf(MEMiHeapHead *h) { for (int i = 0; i < g_nn; ++i) if (g_names[i].first == h) return g_names[i].second; return "?"; }
void walk(MEMiHeapHead *h, uintptr_t base, V<Blk> &used, V<Blk> &freeb, V<std::array<u32, 3>> &heaps) {
    const char *name = nameOf(h);
    heaps.push_back({(u32)((uintptr_t)h->m_heapStart - base), (u32)((uintptr_t)h->m_heapEnd - base), (u32)h->m_signature});
    if (h->m_signature == 0x45585048u) {
        auto *e = static_cast<MEMiExpHeapHead *>(h);
        for (auto *b = e->m_usedBlocks.m_head; b; b = b->m_link.m_next) used.push_back({(u32)((uintptr_t)b->getMemoryStart() - base), b->m_size, name});
        for (auto *b = e->m_freeBlocks.m_head; b; b = b->m_link.m_next) freeb.push_back({(u32)((uintptr_t)b->getMemoryStart() - base), b->m_size, name});
    }
    for (void *c = h->m_childList.getFirst(); c; c = h->m_childList.getNext(c)) walk(static_cast<MEMiHeapHead *>(c), base, used, freeb, heaps);
}
struct Layout { V<Blk> used, freeb; V<std::array<u32, 3>> heaps; };
Layout layoutOf(const Host::Context &c) {   // activates the context, walks the live heap tree
    Host::Context::SetActiveContext(c);
    g_nn = 0;
    for (void *o = EGG::Heap::s_heapList.getFirst(); o; o = EGG::Heap::s_heapList.getNext(o)) {
        auto *h = reinterpret_cast<EGG::Heap *>(o);
        if (g_nn < 256) g_names[g_nn++] = {h->m_handle, h->m_name ? h->m_name : "(null)"};
    }
    Layout L; uintptr_t base = reinterpret_cast<uintptr_t>(EGG::SceneManager::s_rootHeap);
    for (void *o = MEMiHeapHead::s_rootList.getFirst(); o; o = MEMiHeapHead::s_rootList.getNext(o)) walk(static_cast<MEMiHeapHead *>(o), base, L.used, L.freeb, L.heaps);
    auto key = [](const Blk &a, const Blk &b) { return a.start < b.start; };
    std::sort(L.used.begin(), L.used.end(), key); std::sort(L.freeb.begin(), L.freeb.end(), key);
    return L;
}
bool sameBlocks(const V<Blk> &a, const V<Blk> &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (a[i].start != b[i].start || a[i].size != b[i].size) return false;
    return true;
}
} // namespace

KX2System *KX2System::CreateInstance() {
    ASSERT(!s_instance);
    auto *p = EGG::egg_new<KX2System>();
    s_instance = p;
    return p;
}

void KX2System::parseOptions(int argc, char **argv) {
    char *keep[64]; int nk = 0;
    for (int i = 0; i < argc; ++i) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) {
            char *e = argv[++i];
            while (*e && m_nrows < 16) { m_rows[m_nrows++] = (u32)strtoul(e, &e, 10); if (*e == ',') ++e; }
        } else if (!strcmp(argv[i], "-k") && i + 1 < argc) m_k = (u32)strtoul(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "-j") && i + 1 < argc) m_jsonName = argv[++i];
        else if (nk < 64) keep[nk++] = argv[i];
    }
    KDumpSystem::parseOptions(nk, keep);
}

bool KX2System::run() {
    ASSERT(m_jsonName && m_nrows > 0);
    // ---- phase 1: uninterrupted replay; baseline rows; Contexts at GO and at each target row ----
    V<Row> base; base.reserve(20000); int first = -1;
    Ctx *cGo = nullptr; Host::StateRowWriter wGo;
    Ctx *cR[16] = {}; Host::StateRowWriter wR[16];
    while (!calcEnd()) {
        m_sceneMgr->calc();
        Row r; if (!m_writer.fill(r.data())) { ++m_frameIdx; continue; }
        base.push_back(r); ++m_frameIdx;
        int idx = (int)base.size() - 1;
        if (first < 0 && r[2] >= 2.0f) { first = idx; cGo = newCtx(); wGo = m_writer; }
        for (size_t i = 0; i < m_nrows; ++i) if (first >= 0 && idx == first + (int)m_rows[i]) { cR[i] = newCtx(); wR[i] = m_writer; }
    }
    ASSERT(first >= 0);
    FILE *jf = fopen(m_jsonName, "w");
#define J(...) fprintf(jf, __VA_ARGS__)
    J("{\"schema\":\"obl-x2-import/1\",\"rows_total\":%zu,\"first_race_row\":%d,\"k\":%u,\"points\":[\n", base.size(), first, m_k);

    auto compare = [&](size_t i, V<Row> &got, int &div, V<int> &cols) {
        div = -1; cols.clear();
        u32 start = first + m_rows[i] + 1;
        for (u32 j = 0; j < got.size(); ++j) {
            if (start + j >= base.size()) break;
            if (memcmp(got[j].data(), base[start + j].data(), sizeof(Row)) != 0) {
                div = (int)j;
                for (u32 c = 0; c < Host::STATE_ROW_FLOATS && cols.size() < 8; ++c)
                    if (memcmp(&got[j][c], &base[start + j][c], 4) != 0) cols.push_back((int)c);
                return false;
            }
        }
        return true;
    };
    // continue K rows from the currently ACTIVE memory image, with writer state w
    auto cont = [&](const Host::StateRowWriter &w) {
        V<Row> out; m_writer = w;
        for (u32 j = 0; j < m_k; ++j) { m_sceneMgr->calc(); Row r; if (!m_writer.fill(r.data())) break; out.push_back(r); }
        return out;
    };
    auto hybrid = [&](const Host::Context &go, const Host::Context &donor, const V<Unit> &us, const V<bool> &on, bool staticsFromDonor) {
        Host::Context H(go);
        for (size_t u = 0; u < us.size(); ++u) if (on[u]) memcpy((char *)H.m_contextMemory + us[u].off, (char *)donor.m_contextMemory + us[u].off, us[u].len);
        if (staticsFromDonor) H.m_statics = donor.m_statics;
        return H;
    };
    uintptr_t exe = (uintptr_t)&__executable_start;
    for (size_t i = 0; i < m_nrows; ++i) {
        if (!cR[i]) { J("%s{\"row\":%u,\"error\":\"row beyond the replay\"}\n", i ? "," : "", m_rows[i]); continue; }
        const Host::Context &go = *cGo, &dn = *cR[i];
        // layout comparison (used and free block structure, heap spans) between the GO image and the row-R image
        Layout Lg = layoutOf(go), Lr = layoutOf(dn);
        bool usedEq = sameBlocks(Lg.used, Lr.used), freeEq = sameBlocks(Lg.freeb, Lr.freeb), heapsEq = Lg.heaps == Lr.heaps;
        bool staticsEq = memcmp(&go.m_statics, &dn.m_statics, sizeof(go.m_statics)) == 0;
        // known instance pointers (offsets into the heap image) for ownership labelling, taken from the row-R image
        Host::Context::SetActiveContext(dn);
        uintptr_t b0 = reinterpret_cast<uintptr_t>(EGG::SceneManager::s_rootHeap);
        V<std::pair<const char *, u32>> inst;
        auto P = [&](const char *n, const void *p) { if (p) inst.push_back({n, (u32)((uintptr_t)p - b0)}); };
        P("RaceManager", System::RaceManager::s_instance); P("KartObjectManager", Kart::KartObjectManager::s_instance);
        if (auto *k = Kart::KartObjectManager::s_instance) if (auto *o = k->object(0)) P("KartObject0", o);
        // units: used payload blocks that differ + diff runs outside used payloads (allocator metadata / free payload)
        const u8 *A = (const u8 *)go.m_contextMemory, *B = (const u8 *)dn.m_contextMemory;
        V<char> inUsed(MEMORY_SPACE_SIZE, 0);
        for (auto &b : Lr.used) for (u32 x = b.start; x < b.start + b.size && x < MEMORY_SPACE_SIZE; ++x) inUsed[x] = 1;
        V<Unit> us;
        auto owner = [&](u32 off) { for (auto &p : inst) if (off >= p.second && off < p.second + 4) return p.first; return ""; };
        for (auto &b : Lr.used) if (memcmp(A + b.start, B + b.start, b.size) != 0) {
            u64 f8 = 0; if (b.size >= 8) memcpy(&f8, B + b.start, 8);
            us.push_back({b.start, b.size, "used_block", b.heap, f8, owner(b.start)});
        }
        for (u32 x = 0; x < MEMORY_SPACE_SIZE;) {
            if (inUsed[x] || A[x] == B[x]) { ++x; continue; }
            u32 s = x, last = x, y = x + 1;
            while (y < MEMORY_SPACE_SIZE && y - last <= 64) { if (!inUsed[y] && A[y] != B[y]) last = y; ++y; }
            us.push_back({s, last - s + 1, "outside_used_payload", "", 0, ""});
            x = last + 1;
        }
        size_t nUnits = us.size();
        V<Unit> all = us; V<bool> on(nUnits, true);
        // tests --------------------------------------------------------------------------------
        int div; V<int> cols;
        auto test = [&](const V<bool> &sel, bool stat, const Host::Context &donor, size_t rowIdx, int &d, V<int> &c) {
            Host::Context H = hybrid(go, donor, all, sel, stat); Host::Context::SetActiveContext(H);
            auto got = cont(wR[rowIdx]); return compare(rowIdx, got, d, c) && got.size() == m_k;
        };
        Host::Context::SetActiveContext(dn); auto g0 = cont(wR[i]); bool nativeOk = compare(i, g0, div, cols) && g0.size() == m_k;     // native control
        V<bool> none(nUnits, false);
        int dN; V<int> cN; bool noneOk = test(none, false, dn, i, dN, cN);                                                   // control: import nothing
        bool fullOk = test(on, !staticsEq, dn, i, div, cols); int fdiv = div; V<int> fcols = cols;
        J("%s{\"row\":%u,\"abs_row\":%d,\"layout\":{\"used_blocks_go\":%zu,\"used_blocks_R\":%zu,\"used_equal\":%s,\"free_equal\":%s,\"heap_spans_equal\":%s,\"statics_equal\":%s},\"units_total\":%zu,"
          "\"native_restore_continuation_exact\":%s,\"control_import_nothing_exact\":%s,\"control_import_nothing_first_div\":%d,\"all_units_import_exact\":%s,\"all_units_first_div\":%d",
          i ? "," : "", m_rows[i], first + (int)m_rows[i], Lg.used.size(), Lr.used.size(), usedEq ? "true" : "false", freeEq ? "true" : "false", heapsEq ? "true" : "false", staticsEq ? "true" : "false",
          nUnits, nativeOk ? "true" : "false", noneOk ? "true" : "false", dN, fullOk ? "true" : "false", fdiv);
        if (fullOk) {
            // 1-minimal reduction: drop any unit whose removal still gives an exact continuation; repeat until stable
            bool changed = true; bool stat = !staticsEq; int pass = 0;
            while (changed && pass < 4) {
                changed = false; ++pass;
                for (size_t u = 0; u < nUnits; ++u) if (on[u]) { on[u] = false; int d; V<int> c; if (test(on, stat, dn, i, d, c)) changed = true; else on[u] = true; }
                if (stat) { int d; V<int> c; if (test(on, false, dn, i, d, c)) { stat = false; changed = true; } }
            }
            size_t kept = 0, keptBytes = 0; for (size_t u = 0; u < nUnits; ++u) if (on[u]) { ++kept; keptBytes += all[u].len; }
            size_t totBytes = 0; for (auto &u : all) totBytes += u.len;
            J(",\"minimal\":{\"units\":%zu,\"bytes\":%zu,\"of_units\":%zu,\"of_bytes\":%zu,\"statics_needed\":%s,\"passes\":%d,\"list\":[\n", kept, keptBytes, nUnits, totBytes, stat ? "true" : "false", pass);
            bool firstU = true;
            for (size_t u = 0; u < nUnits; ++u) if (on[u]) {
                // sensitivity: removing this unit from the minimal set must break the continuation (first divergence recorded)
                V<bool> s2 = on; s2[u] = false; int d; V<int> c; bool ex = test(s2, stat, dn, i, d, c);
                J("%s{\"off\":%u,\"len\":%u,\"kind\":\"%s\",\"heap\":\"%s\",\"first8_minus_exe\":%lld,\"owner\":\"%s\",\"removal_still_exact\":%s,\"removal_first_div_row_offset\":%d,\"removal_first_div_cols\":[",
                  firstU ? "" : ",", all[u].off, all[u].len, all[u].kind, all[u].heap, (long long)((int64_t)all[u].first8 - (int64_t)exe), all[u].owner, ex ? "true" : "false", d);
                for (size_t q = 0; q < c.size(); ++q) J("%s%d", q ? "," : "", c[q]);
                J("]}\n"); firstU = false;
            }
            J("]}");
            // wrong-state control: units from a DIFFERENT row's image applied at this point
            for (size_t o = 0; o < m_nrows; ++o) if (o != i && cR[o]) {
                int d; V<int> c; Host::Context H = hybrid(go, *cR[o], all, V<bool>(nUnits, true), true);
                Host::Context::SetActiveContext(H); auto got = cont(wR[i]); bool ex = compare(i, got, d, c) && got.size() == m_k;
                J(",\"control_wrong_row_%u_exact\":%s,\"control_wrong_row_%u_first_div\":%d", m_rows[o], ex ? "true" : "false", m_rows[o], d);
            }
        } else {
            J(",\"all_units_first_div_cols\":["); for (size_t q = 0; q < fcols.size(); ++q) J("%s%d", q ? "," : "", fcols[q]); J("]");
        }
        J("}\n");
        // instance table for offline ownership labelling
        (void)inst;
    }
    J("]}\n"); fclose(jf);
    REPORT("X2 done rows=%zu first=%d", base.size(), first);
    return true;
}
} // namespace Kinoko
