#include <string>
#include <vector>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

namespace {
// UNE RACINE DE TEST : tient une liste de cellules, comme le fera la Vm.
struct Racines final : RootSource {
  std::vector<Cell*> tenues;
  void trace_roots(Tracer& t) override { for (Cell* c : tenues) t.trace(c); }
};
}  // namespace

TEST(web_js_gc_an_unreachable_object_is_collected) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  (void)h.new_object(nullptr);
  const size_t avant = h.cells_for_tests();
  REQUIRE(h.collect_when_idle());
  CHECK(h.cells_for_tests() < avant);
  h.remove_root_source(&r);
}

TEST(web_js_gc_a_rooted_object_and_everything_it_reaches_survive) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  PlainObj* o = h.new_object(nullptr);
  Str* s = h.new_string(u"valeur");
  REQUIRE(o->add_own(h, h.intern(u"k"), Value::string(s), kDefaultData));
  r.tenues.push_back(o);
  REQUIRE(h.collect_when_idle());
  REQUIRE(h.collect_when_idle());              // DEUX fois : le démarquage doit avoir eu lieu
  const Property* p = o->find_own(h.intern(u"k"));
  REQUIRE(p != nullptr);
  CHECK(same_text(p->value.as_str(), s));      // sous ASan : un UAF ici si s a été balayée
  h.remove_root_source(&r);
}

TEST(web_js_gc_marks_a_hundred_thousand_deep_chain_without_recursing) {
  // var o={}; var p=o; for(var i=0;i<1e5;i++){p.n={}; p=p.n;}
  Heap h;
  Racines r;
  h.add_root_source(&r);
  PlainObj* tete = h.new_object(nullptr);
  r.tenues.push_back(tete);
  PlainObj* p = tete;
  Str* n = h.intern(u"n");
  for (int i = 0; i < 100000; ++i) {
    PlainObj* q = h.new_object(nullptr);
    REQUIRE(q != nullptr);
    REQUIRE(p->add_own(h, n, Value::object(q), kDefaultData));
    p = q;
  }
  const size_t avant = h.cells_for_tests();
  REQUIRE(h.collect_when_idle());              // un marqueur récursif meurt ICI sous -O0
  CHECK_EQ(h.cells_for_tests(), avant);
  h.remove_root_source(&r);
}

TEST(web_js_gc_an_unreferenced_name_leaves_the_intern_table) {
  Heap h;
  (void)h.intern(u"ephemere");
  REQUIRE_EQ(h.interned_for_tests(), size_t(1));
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(h.interned_for_tests(), size_t(0));
  Str* a = h.intern(u"ephemere");              // réinterné : la tombe n'a rien cassé
  CHECK(a != nullptr);
  CHECK(a == h.intern(u"ephemere"));
}

namespace {
// UNE TABLE FAIBLE DE TEST, qui vérifie l'ORDRE : au moment où elle est
// appelée, le marquage est fini (les tenues sont marquées) et le balayage n'a
// pas commencé (les autres sont encore allouées, lisibles sous ASan).
struct Faible final : WeakHolder {
  std::vector<Cell*> entrees;
  size_t marquees_vues = 0;
  void drop_unmarked() override {
    std::vector<Cell*> gardees;
    for (Cell* c : entrees) {
      if (is_marked(c)) { gardees.push_back(c); ++marquees_vues; }
      else { (void)c->cell_kind(); }           // LIRE une cellule condamnée : ASan crie si déjà libérée
    }
    entrees = gardees;
  }
};
}  // namespace

TEST(web_js_gc_a_weak_table_runs_after_marking_and_before_sweeping) {
  Heap h;
  Racines r;
  Faible f;
  h.add_root_source(&r);
  h.add_weak_holder(&f);
  PlainObj* tenu = h.new_object(nullptr);
  PlainObj* lache = h.new_object(nullptr);
  r.tenues.push_back(tenu);
  f.entrees = {tenu, lache};
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(f.marquees_vues, size_t(1));
  REQUIRE_EQ(f.entrees.size(), size_t(1));
  CHECK(f.entrees[0] == tenu);
  h.remove_weak_holder(&f);
  h.remove_root_source(&r);
}

TEST(web_js_gc_collect_when_idle_refuses_during_an_execution) {
  Heap h;
  {
    Heap::Execution ex(h);
    CHECK(!h.collect_when_idle());
    CHECK_EQ(h.collections_for_tests(), size_t(0));
  }
  CHECK(h.collect_when_idle());
}

TEST(web_js_gc_the_stress_mode_makes_every_check_a_pressure) {
  Heap h;
  CHECK(!h.pressure());
  h.set_gc_stress_for_tests(true);
  CHECK(h.pressure());
}

TEST(web_js_gc_test_limits_reach_the_ceiling_with_a_small_fixture) {
  Heap h;
  h.set_limits_for_tests(4096, 8192);
  int n = 0;
  while (h.new_object(nullptr) != nullptr) ++n;
  CHECK(n > 0);
  CHECK(h.pressure());
}

TEST(web_js_gc_an_array_keeps_its_dense_elements_and_an_env_its_chain) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  Arr* a = h.new_array(nullptr);
  Str* s = h.new_string(u"dense");
  REQUIRE(a->put_index(h, 0, Value::string(s)));
  Env* e = h.new_env(EnvKind::Declarative, nullptr, nullptr);
  Env* f = h.new_env(EnvKind::Declarative, nullptr, e);
  REQUIRE(a != nullptr && e != nullptr && f != nullptr);
  r.tenues = {a, f};
  const size_t avant = h.cells_for_tests();
  (void)h.new_object(nullptr);
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(h.cells_for_tests(), avant);            // seule l'orpheline est partie
  CHECK(same_text(a->dense()[0].as_str(), s));
  h.remove_root_source(&r);
}

// LE PIEGE DES TOMBES : sans reindexation a la purge, des noms ephemeres
// successifs remplissent la table de tombes, le compte vivant reste bas, la
// croissance ne se declenche jamais et la sonde (qui s'arrete sur nullptr) ne
// termine plus.
TEST(web_js_gc_tombstones_never_fill_the_intern_table) {
  Heap h;
  for (int tour = 0; tour < 400; ++tour) {         // bien plus que la capacite initiale (64)
    for (int i = 0; i < 20; ++i) {
      const std::string nom = "n" + std::to_string(tour) + "_" + std::to_string(i);
      Str* s = h.intern(std::u16string(nom.begin(), nom.end()));
      REQUIRE(s != nullptr);
    }
    REQUIRE(h.collect_when_idle());
    REQUIRE_EQ(h.interned_for_tests(), size_t(0));
  }
}

// DEFAUT DU BRIEF (mutation d) : sans demarquage, le cas « rooted » reste vert
// -- une cellule restee marquee survit simplement. Ce qui trahit l'absence de
// demarquage, c'est une cellule LACHEE apres une premiere collecte.
TEST(web_js_gc_a_survivor_is_unmarked_so_it_dies_once_released) {
  Heap h;
  Racines r;
  h.add_root_source(&r);
  PlainObj* o = h.new_object(nullptr);
  r.tenues.push_back(o);
  REQUIRE(h.collect_when_idle());
  const size_t avant = h.cells_for_tests();
  r.tenues.clear();
  REQUIRE(h.collect_when_idle());
  CHECK(h.cells_for_tests() < avant);
  h.remove_root_source(&r);
}
