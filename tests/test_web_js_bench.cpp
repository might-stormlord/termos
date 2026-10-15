#include <chrono>
#include <cstdio>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

namespace {
// Sous ASan/Debug un million de cellules depasse le delai du harnais : un banc
// ne mesure que le Release, il ne fait pas echouer le Debug.
#ifdef NDEBUG
constexpr int kPasses = 10;
constexpr const char* kEtiquette = "";
#else
constexpr int kPasses = 1;
constexpr const char* kEtiquette = " (Debug, 1 passe, non comparable)";
#endif
}  // namespace

// MESURE N° 3 DU §16.3 : LA PAUSE DE collect_garbage() -- la seule section
// ininterruptible de web/js -- contre le budget de 100 ms du §14.3 du maître.
// Protocole du §16.2 : dix passes, min ET max SÉPARÉS.
TEST(web_js_bench_gc_pause_on_a_full_live_heap) {
  struct R final : RootSource {
    PlainObj* tete = nullptr;
    void trace_roots(Tracer& t) override { t.trace(tete); }
  } r;
  double mn = 1e18, mx = 0;
  size_t cellules = 0;
  for (int passe = 0; passe < 10; ++passe) {
    Heap h;
    h.add_root_source(&r);
    r.tete = h.new_object(nullptr);
    PlainObj* p = r.tete;
    Str* n = h.intern(u"n");
    while (h.live_bytes_for_tests() < Heap::kSoftBytes) {   // un tas PLEIN de vivants
      PlainObj* q = h.new_object(nullptr);
      if (q == nullptr || !p->add_own(h, n, Value::object(q), kDefaultData)) break;
      p = q;
    }
    cellules = h.cells_for_tests();
    const auto a = std::chrono::steady_clock::now();
    (void)h.collect_when_idle();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    if (ms < mn) mn = ms;
    if (ms > mx) mx = ms;
    h.remove_root_source(&r);
  }
  std::printf("  BANC%s gc : %zu cellules vivantes, pause min %.1f ms max %.1f ms (budget 100 ms)\n",
              kEtiquette, cellules, mn, mx);
}

namespace {
// Un tas de PETITES cellules : des chaines de 1 a 4 unites, tenues par UN tableau.
// `jusqu_au_plafond` : remplir tant que le tas accepte (new_string/put_index refusent
// au plafond dur) ; sinon jusqu'a kSoftBytes.
void banc_petites_cellules(const char* nom, bool jusqu_au_plafond) {
  struct R final : RootSource {
    Arr* a = nullptr;
    void trace_roots(Tracer& t) override { t.trace(a); }
  } r;
  double mn = 1e18, mx = 0;
  size_t cellules = 0, octets = 0;
  for (int passe = 0; passe < kPasses; ++passe) {
    Heap h;
    h.add_root_source(&r);
    r.a = h.new_array(nullptr);
    static constexpr char16_t kTexte[] = u"abcd";
    for (uint32_t i = 0; r.a != nullptr; ++i) {
      if (!jusqu_au_plafond && h.live_bytes_for_tests() >= Heap::kSoftBytes) break;
      Str* s = h.new_string(std::u16string_view(kTexte, 1 + (i & 3)));
      if (s == nullptr || !r.a->put_index(h, i, Value::string(s))) break;
    }
    cellules = h.cells_for_tests();
    octets = h.live_bytes_for_tests();   // au moment ou le remplissage s'arrete
    const auto a = std::chrono::steady_clock::now();
    (void)h.collect_when_idle();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    if (ms < mn) mn = ms;
    if (ms > mx) mx = ms;
    h.remove_root_source(&r);
  }
  std::printf("  BANC%s gc %s : %zu cellules vivantes, %zu octets comptes (plafond dur %zu), pause min %.1f ms max %.1f ms (budget 100 ms)\n",
              kEtiquette, nom, cellules, octets, Heap::kHardBytes, mn, mx);
}
}  // namespace

TEST(web_js_bench_gc_pause_on_a_full_live_heap_of_small_cells) {
  banc_petites_cellules("petites cellules, mou", false);
#ifdef NDEBUG
  banc_petites_cellules("petites cellules, plafond dur", true);
#endif
}
