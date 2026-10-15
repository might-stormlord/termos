#include <chrono>
#include <cstdio>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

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
  std::printf("  BANC gc : %zu cellules vivantes, pause min %.1f ms max %.1f ms (budget 100 ms)\n",
              cellules, mn, mx);
}
