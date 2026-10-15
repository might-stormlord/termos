// LE LANGAGE SEUL (§4.6, §18.5 de la spec du J3). Ce fichier n'inclut QUE
// harness.hpp, web/js/js.hpp et web/engine/interrupt.hpp -- la règle des tests
// de couches.py (tâche 1) le refuse sinon.
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web::js;

namespace {
// ⚠️ PAS de REQUIRE ici : sa forme est un `return;` nu, qui ne compile que dans
// une fonction void (tests/harness.hpp). Une exception est rattrapée par
// tests/main.cpp et devient un échec propre du cas.
Str* S(Heap& h, std::u16string_view s) {
  Str* r = h.new_string(s);
  if (r == nullptr) throw std::runtime_error("new_string a rendu nullptr");
  return r;
}
// ⚠️ UNE SEULE chaîne source : `std::u16string(std::to_string(i).begin(),
// std::to_string(i).end())` prendrait begin() et end() de DEUX temporaires
// différents -- comportement indéfini, que la première rédaction de ce plan
// contenait.
std::u16string u16(const std::string& s) { return std::u16string(s.begin(), s.end()); }
}  // namespace

TEST(web_js_a_string_counts_utf16_units_not_code_points) {
  Heap h;
  CHECK_EQ(S(h, u"é")->length(), size_t(1));
  CHECK_EQ(S(h, u"\U0001F600")->length(), size_t(2));   // une paire de substitution
  CHECK_EQ(S(h, u"\xD800")->length(), size_t(1));       // substitut ISOLÉ : légal ici
}

TEST(web_js_interning_shares_a_name_and_content_never_is) {
  Heap h;
  Str* a = h.intern(u"firstChild");
  Str* b = h.intern(u"firstChild");
  CHECK(a == b);
  CHECK(a->interned());
  Str* c = S(h, u"firstChild");
  Str* d = S(h, u"firstChild");
  CHECK(c != d);
  CHECK(!c->interned());
  CHECK(same_text(a, c));
}

TEST(web_js_strict_equality_follows_es51_not_cpp) {
  Heap h;
  const double nan = std::numeric_limits<double>::quiet_NaN();
  CHECK(!strict_equals(Value::number(nan), Value::number(nan)));
  CHECK(strict_equals(Value::number(0.0), Value::number(-0.0)));
  CHECK(!same_value(Value::number(0.0), Value::number(-0.0)));
  CHECK(same_value(Value::number(nan), Value::number(nan)));
  CHECK(strict_equals(Value::string(S(h, u"ab")), Value::string(S(h, u"ab"))));   // CONTENU
  PlainObj* o1 = h.new_object(nullptr);
  PlainObj* o2 = h.new_object(nullptr);
  CHECK(strict_equals(Value::object(o1), Value::object(o1)));
  CHECK(!strict_equals(Value::object(o1), Value::object(o2)));                    // IDENTITÉ
  CHECK(!strict_equals(Value::undefined(), Value::null()));
}

TEST(web_js_to_boolean_has_exactly_seven_false_values) {
  Heap h;
  CHECK(!to_boolean(Value::undefined()));
  CHECK(!to_boolean(Value::null()));
  CHECK(!to_boolean(Value::boolean(false)));
  CHECK(!to_boolean(Value::number(0.0)));
  CHECK(!to_boolean(Value::number(-0.0)));
  CHECK(!to_boolean(Value::number(std::nan(""))));
  CHECK(!to_boolean(Value::string(S(h, u""))));
  CHECK(to_boolean(Value::string(S(h, u"0"))));        // la chaîne "0" est VRAIE
  CHECK(to_boolean(Value::string(S(h, u"false"))));
  CHECK(to_boolean(Value::object(h.new_object(nullptr))));
}

TEST(web_js_to_int32_wraps_modulo_two_to_the_32) {
  CHECK_EQ(to_int32(4294967297.0), 1);
  CHECK_EQ(to_int32(2147483648.0), -2147483647 - 1);
  CHECK_EQ(to_int32(-1.0), -1);
  CHECK_EQ(to_int32(std::nan("")), 0);
  CHECK_EQ(to_int32(std::numeric_limits<double>::infinity()), 0);
  CHECK_EQ(to_int32(-2.7), -2);                  // troncature vers zéro
  CHECK_EQ(to_int32(1e20), 1661992960);          // 1e20 mod 2^32, signé
  CHECK_EQ(to_uint32(-1.0), 4294967295u);
}

TEST(web_js_a_default_value_is_a_constant_undefined) {
  constexpr Value v{};                           // D.2 m29 : doit COMPILER
  static_assert(v.js_type() == Type::Undefined);
  CHECK(v.as_cell() == nullptr);
}

TEST(web_js_own_properties_keep_insertion_order_across_delete) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"b"), Value::number(1), kDefaultData));
  REQUIRE(o->add_own(h, h.intern(u"a"), Value::number(2), kDefaultData));
  REQUIRE(o->add_own(h, h.intern(u"c"), Value::number(3), kDefaultData));
  REQUIRE(o->remove_own(h.intern(u"b")));
  REQUIRE(o->add_own(h, h.intern(u"b"), Value::number(4), kDefaultData));
  REQUIRE_EQ(o->own_count(), size_t(3));
  CHECK(same_text(o->own_at(0).key, h.intern(u"a")));
  CHECK(same_text(o->own_at(1).key, h.intern(u"c")));
  CHECK(same_text(o->own_at(2).key, h.intern(u"b")));   // ré-ajoutée : EN FIN
}

TEST(web_js_a_computed_key_finds_an_interned_one_by_content) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"k"), Value::number(7), kDefaultData));
  const Property* p = o->find_own(S(h, u"k"));          // clé CALCULÉE, non internée
  REQUIRE(p != nullptr);
  CHECK_EQ(p->value.as_number(), 7.0);
}

TEST(web_js_ten_thousand_properties_stay_findable_past_the_index_threshold) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  for (int i = 0; i < 10000; ++i) {
    const std::u16string k = u"k" + u16(std::to_string(i));
    REQUIRE(o->add_own(h, S(h, k), Value::number(i), kDefaultData));
  }
  for (int i = 0; i < 10000; i += 997) {
    const std::u16string k = u"k" + u16(std::to_string(i));
    const Property* p = o->find_own(S(h, k));
    REQUIRE(p != nullptr);
    CHECK_EQ(p->value.as_number(), double(i));
  }
  CHECK(o->remove_own(S(h, u"k5000")));
  CHECK(o->find_own(S(h, u"k5000")) == nullptr);
  CHECK(o->find_own(S(h, u"k5001")) != nullptr);   // le réindexage n'a rien perdu
}

TEST(web_js_a_non_configurable_property_cannot_be_removed) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  REQUIRE(o->add_own(h, h.intern(u"x"), Value::number(1), kWritable | kEnumerable));
  CHECK(!o->remove_own(h.intern(u"x")));
  CHECK(o->find_own(h.intern(u"x")) != nullptr);
}

TEST(web_js_an_array_write_past_the_end_moves_length_without_a_dense_hole) {
  Heap h;
  Arr* a = h.new_array(nullptr);
  REQUIRE(a->put_index(h, 0, Value::number(1)));
  REQUIRE(a->put_index(h, 1, Value::number(2)));
  CHECK_EQ(a->dense().size(), size_t(2));
  REQUIRE(a->put_index(h, 1000000, Value::number(3)));
  CHECK_EQ(a->length(), 1000001u);
  CHECK(a->dense().size() < 1000);             // AUCUN million de cases allouées
  REQUIRE(a->set_length(h, 1));
  CHECK_EQ(a->length(), 1u);
  CHECK_EQ(a->dense().size(), size_t(1));
  CHECK(a->find_own(S(h, u"1000000")) == nullptr);
}

TEST(web_js_the_index_two_to_the_32_minus_one_is_not_an_array_index) {
  Heap h;
  Arr* a = h.new_array(nullptr);
  REQUIRE(a->put_index(h, 4294967295u, Value::number(1)));   // propriété ORDINAIRE
  CHECK_EQ(a->length(), 0u);
}

TEST(web_js_a_declarative_scope_object_has_no_prototype) {
  Heap h;
  Env* e = h.new_env(EnvKind::Declarative, nullptr, nullptr);
  REQUIRE(e != nullptr);
  CHECK(e->object() != nullptr);
  CHECK(e->object()->prototype() == nullptr);   // §5.4 : sinon `toString` masque une variable externe
}

TEST(web_js_the_heap_refuses_past_its_hard_ceiling_and_says_so) {
  Heap h(64u * 1024u);                          // plafond de 64 Kio
  int n = 0;
  while (h.new_string(std::u16string(1000, u'x')) != nullptr) ++n;
  CHECK(n > 10);
  CHECK(n < 40);                                // ~2 Kio par chaîne : borné
  CHECK(h.live_bytes_for_tests() <= 64u * 1024u);
}

TEST(web_js_the_heap_charges_the_vectors_behind_an_object) {
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  const size_t avant = h.live_bytes_for_tests();
  for (int i = 0; i < 100; ++i) {
    REQUIRE(o->add_own(h, S(h, u"p" + std::u16string(1, char16_t(u'A' + i % 26)) + char16_t(u'a' + i / 26)),
                       Value::number(i), kDefaultData));
  }
  // 100 propriétés DE 40 octets AU MOINS, plus leurs 100 clés : le vecteur
  // compte. Sans la charge du vecteur, ce delta ne verrait que les chaînes.
  CHECK(h.live_bytes_for_tests() - avant >= 100 * sizeof(Property));
}

TEST(web_js_destroying_a_heap_destroys_every_cell_kind_exactly) {
  // SOUS ASan, c'est le cas qui prouve la destruction exacte : un
  // `delete static_cast<Obj*>` sur un Arr fuirait le vecteur dense ou
  // corromprait le tas. Sans assertion : le rapport ASan EST l'assertion.
  Heap h;
  for (int i = 0; i < 1000; ++i) {
    (void)h.new_string(u"abc");
    PlainObj* o = h.new_object(nullptr);
    (void)o->add_own(h, h.intern(u"x"), Value::number(i), kDefaultData);
    Arr* a = h.new_array(nullptr);
    (void)a->put_index(h, 0, Value::object(o));
    (void)h.new_env(EnvKind::Declarative, nullptr, nullptr);
  }
  CHECK_EQ(h.cells_for_tests(), size_t(4000 + 1000 /* objets des Env */ + 1 /* "x" interné */));
}

TEST(web_js_set_length_stops_at_a_non_configurable_index_and_destroys_nothing_below) {
  // ES5.1 §15.4.5.1 : on supprime de haut en bas et on s'arrête au premier refus.
  Heap h;
  Arr* a = h.new_array(nullptr);
  for (uint32_t i = 0; i < 5; ++i) REQUIRE(a->put_index(h, i, Value::number(i)));
  REQUIRE(a->put_index(h, 7, Value::number(7)));
  REQUIRE(a->put_index(h, 8, Value::number(8)));
  Property* p8 = a->find_own(S(h, u"8"));
  REQUIRE(p8 != nullptr);
  p8->flags = kWritable | kEnumerable;                 // NON configurable
  REQUIRE_EQ(a->length(), 9u);
  CHECK(!a->set_length(h, 2));                         // refusé : plancher = 9
  CHECK_EQ(a->length(), 9u);
  CHECK_EQ(a->dense().size(), size_t(5));              // rien détruit sous le plancher
  CHECK(a->find_own(S(h, u"7")) != nullptr);
  CHECK(a->find_own(S(h, u"8")) != nullptr);
}

TEST(web_js_accounting_stays_symmetric_through_growth_removal_and_truncation) {
  // Le assert de ~Heap (live_ == table d'internement seule) est l'assertion :
  // il ne mord qu'en Debug.
  Heap h;
  PlainObj* o = h.new_object(nullptr);
  for (int i = 0; i < 300; ++i)
    REQUIRE(o->add_own(h, S(h, u"p" + u16(std::to_string(i))), Value::number(i), kDefaultData));
  for (int i = 0; i < 300; i += 3) REQUIRE(o->remove_own(S(h, u"p" + u16(std::to_string(i)))));
  Arr* a = h.new_array(nullptr);
  for (uint32_t i = 0; i < 50; ++i) REQUIRE(a->put_index(h, i, Value::number(i)));
  REQUIRE(a->put_index(h, 5000, Value::number(1)));
  REQUIRE(a->put_index(h, 4294967295u, Value::number(1)));
  REQUIRE(a->set_length(h, 10));
  (void)h.intern(u"x");
  (void)h.new_env(EnvKind::Declarative, nullptr, nullptr);
  CHECK(h.live_bytes_for_tests() > 0);
}

TEST(web_js_the_ceiling_still_refuses_once_live_bytes_exceed_it) {
  // charge_forced peut pousser live_ AU-DESSUS du plafond ; la soustraction
  // non signée `hard_ - live_` s'enroulerait et tout réussirait ensuite.
  Heap h(1024);
  h.charge_forced(2048);
  CHECK(h.new_string(u"x") == nullptr);
  CHECK(!h.charge(1));
  CHECK(h.new_object(nullptr) == nullptr);
  h.decharge(2048);   // l'assert de ~Heap exige la symétrie
}
