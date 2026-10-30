#include <chrono>
#include <cstdio>
#include <string>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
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

namespace {
// /proc/loadavg, consigné avec chaque mesure (§16.2) : une machine chargée
// allonge les durées, et le chiffre ne se lit pas sans elle.
std::string charge_machine() {
  std::FILE* f = std::fopen("/proc/loadavg", "r");
  if (f == nullptr) return "?";
  char buf[128] = {0};
  const bool lu = std::fgets(buf, sizeof buf, f) != nullptr;
  std::fclose(f);
  std::string s = lu ? buf : "?";
  while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
  return s;
}
}  // namespace

// R3 (12a) : LE COÛT DE L'AMORCE, que CHAQUE Vm paie -- compile_bootstrap seul
// (depuis 12c : le SCELLEMENT de l'image, compilée une fois par processus -- la
// règle ci-dessous s'est déclenchée en 12c, à 2,2-2,5 ms),
// puis `Vm vm(h)` entier (construction, compilation, exécution de l'amorce).
// Protocole du §16.2 : dix passes, min ET max SÉPARÉS, la charge consignée.
// En Release ET en Debug (dix passes : la mesure est courte). Il imprime, il
// n'échoue pas (§24.7). LA RÈGLE, écrite AVANT de mesurer : si le min Release de
// compile_bootstrap dépasse 2 ms, ou si la suite Debug a pris plus de 20 %
// depuis 11f, l'étape 8 (l'image d'amorce hors du tas) s'applique.
TEST(web_js_bench_bootstrap_cost) {
  constexpr int kPassesAmorce = 10;
  double cmin = 1e18, cmax = 0, vmin = 1e18, vmax = 0;
  for (int passe = 0; passe < kPassesAmorce; ++passe) {
    Heap h;
    Interrupt in;
    CompileError err;
    const auto a = std::chrono::steady_clock::now();
    Chunk* c = compile_bootstrap(h, in, err);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    CHECK(c != nullptr);
    if (ms < cmin) cmin = ms;
    if (ms > cmax) cmax = ms;
  }
  for (int passe = 0; passe < kPassesAmorce; ++passe) {
    Heap h;
    const auto a = std::chrono::steady_clock::now();
    Vm vm(h);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    CHECK(vm.compiled_its_own_bootstrap_for_tests());
    if (ms < vmin) vmin = ms;
    if (ms > vmax) vmax = ms;
  }
#ifdef NDEBUG
  const char* mode = "Release";
#else
  const char* mode = "Debug";
#endif
  std::printf("  BANC amorce (%s, %d passes) : compile_bootstrap min %.3f ms max %.3f ms ; Vm vm(h) min %.3f ms max %.3f ms"
              " (règle : min Release de compile_bootstrap > 2 ms -> étape 8) ; loadavg %s\n",
              mode, kPassesAmorce, cmin, cmax, vmin, vmax, charge_machine().c_str());
}
