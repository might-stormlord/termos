// LE LANGAGE SEUL (§4.6, §18.5 de la spec du J3). Ce fichier n'inclut QUE
// harness.hpp, web/js/js.hpp et web/engine/interrupt.hpp -- la règle des tests
// de couches.py (tâche 1) le refuse sinon.
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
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

// TÂCHE 8 : l'objet `arguments` (Args) et l'intrinsèque (Fun sans chunk ni
// portée). Le vecteur `mapped_` d'un Args est CHARGÉ à sa capacité et
// DÉCHARGÉ à sa destruction : une collecte de tout rend le tas à ZÉRO octet
// (en Release aussi, où l'assert de ~Heap ne mord pas).
TEST(web_js_an_arguments_object_and_an_intrinsic_are_charged_and_destroyed_exactly) {
  Heap h;
  REQUIRE(h.live_bytes_for_tests() == 0);
  Env* e = h.new_env(EnvKind::Declarative, nullptr, nullptr);
  REQUIRE(e != nullptr);
  std::vector<Str*> noms{h.new_string(u"a"), nullptr, h.new_string(u"c")};
  const size_t avant = h.live_bytes_for_tests();
  Args* a = h.new_arguments(nullptr, e, noms);
  REQUIRE(a != nullptr);
  CHECK(h.live_bytes_for_tests() - avant >= sizeof(Args) + 3 * sizeof(Str*));
  CHECK(a->env() == e);
  CHECK(a->mapped().size() == 3 && a->mapped()[1] == nullptr && a->mapped()[2] == noms[2]);
  a->unmap(0);
  a->unmap(7);   // hors bornes : sans effet
  CHECK(a->mapped()[0] == nullptr);
  CHECK(a->add_own(h, h.new_string(u"0"), Value::number(1), kDefaultData));
  CHECK(Value::object(a).js_type() == Type::Object);
  Fun* f = h.new_intrinsic(nullptr, IntrinsicId::Eval);
  REQUIRE(f != nullptr);
  CHECK(f->form() == FunForm::Intrinsic);
  CHECK(f->intrinsic() == IntrinsicId::Eval);
  CHECK(f->chunk() == nullptr && f->scope() == nullptr);
  CHECK(h.collect_when_idle());   // rien n'est enraciné : tout part
  CHECK_EQ(h.cells_for_tests(), size_t(0));
  CHECK_EQ(h.live_bytes_for_tests(), size_t(0));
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
  // Le assert de ~Heap (live_ == table d'internement seule) est l'assertion
  // en Debug. En RELEASE, où il ne mord pas, la fin du cas fait le même
  // contrôle à la main (comme le cas de l'objet `arguments`) : rien n'est
  // enraciné, la collecte rend tout, et il ne doit rester QUE la table
  // d'internement -- 64 cases, le nom « x » purgé avec le reste.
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
  CHECK(h.collect_when_idle());
  CHECK_EQ(h.cells_for_tests(), size_t(0));
  CHECK_EQ(h.live_bytes_for_tests(), 64 * sizeof(Str*));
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

// --- LE COMPILATEUR (tâche 6) ------------------------------------------------

using sshos::web::Interrupt;

namespace {
std::string dis(Heap& h, std::u16string_view src) {
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, src, CompileMode::Program, in, err);
  if (c == nullptr) return "ERREUR";
  return disassemble_for_tests(*c);
}
CompileError erreur_de_compilation(Heap& h, std::u16string_view src) {   // PAS de REQUIRE
  Interrupt in;
  CompileError err;
  if (Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr)
    throw std::runtime_error("compilation reussie la ou une erreur etait attendue");
  return err;
}
bool contient16(const std::u16string& s, std::u16string_view m) { return s.find(m) != std::u16string::npos; }
}  // namespace

TEST(web_js_compile_an_addition_is_two_constants_and_an_add) {
  Heap h;
  CHECK_EQ(dis(h, u"1+2"), std::string("Const 1\nConst 2\nAdd\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_method_call_keeps_its_receiver_as_this) {
  Heap h;
  CHECK_EQ(dis(h, u"o.m(1)"),
           std::string("GetName o\nDup\nGetProp m\nInsert 1\nConst 1\nCall 1\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_postfix_increment_leaves_the_old_converted_value) {
  Heap h;
  CHECK_EQ(dis(h, u"o.p++"),
           std::string("GetName o\nDup\nGetProp p\nToNumber\nDup\nInsert 2\nInc\nSetProp p\nPop\n"
                       "SetCompletion\nEnd\n"));
}

TEST(web_js_compile_a_template_converts_each_substitution_with_tostring) {
  Heap h;
  CHECK_EQ(dis(h, u"`a${x}b`"),
           std::string("Const \"a\"\nGetName x\nToStringOp\nAdd\nConst \"b\"\nAdd\nSetCompletion\nEnd\n"));
}

// SATELLITE R4a : le refus temporaire est RETIRÉ ; un littéral est compilé
// avec le script (ES5.1 §7.8.5) et instancié par `NewRegex k`.
TEST(web_js_compile_a_regexp_literal_compiles_to_new_regex) {
  Heap h;
  CHECK(dis(h, u"var r = /a/g;").find("NewRegex 0") != std::string::npos);
  const CompileError err = erreur_de_compilation(h, u"var r = /(/;");
  CHECK(err.message.rfind(u"expression régulière invalide", 0) == 0);
  CHECK_EQ(err.line, 1u);
  CHECK_EQ(err.col, 9u);
}

TEST(web_js_compile_hoists_vars_but_not_lets_and_not_inner_functions_vars) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"var a; { var b; let c; } function f(){ var d; }",
                               CompileMode::Program, in, err);
  REQUIRE(c != nullptr);
  const FunctionTemplate& prog = c->gabarits[0];
  REQUIRE_EQ(prog.vars.size(), size_t(2));
  CHECK(prog.vars[0]->view() == u"a");
  CHECK(prog.vars[1]->view() == u"b");
  REQUIRE_EQ(prog.fonctions.size(), size_t(1));
  const FunctionTemplate& f = c->gabarits[prog.fonctions[0]];
  REQUIRE_EQ(f.vars.size(), size_t(1));
  CHECK(f.vars[0]->view() == u"d");
}

TEST(web_js_compile_a_hundred_thousand_term_concatenation_without_recursing) {
  // L'épine gauche que l'analyseur produit par une boucle : le compilateur la
  // descend par une boucle aussi. EN DEBUG, une descente récursive meurt ici.
  Heap h;
  std::u16string src = u"a";
  for (int i = 0; i < 100000; ++i) src += u"+a";
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

TEST(web_js_compile_a_hundred_thousand_link_conditional_chain_without_recursing) {
  // L'épine DROITE de `?:` (terser y compile ses tables) : l'analyseur la lit
  // sans la compter dans la borne, le compilateur doit la descendre en boucle.
  Heap h;
  // La forme du cas jumeau de l'analyseur : en Debug, l'ANALYSE de cent
  // mille maillons coûte déjà l'essentiel des 30 s du délai par cas.
  std::u16string src = u"function f(x){ return ";
  for (int i = 0; i < 100000; ++i) src += u"1===x?a:";
  src += u"b }";
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

TEST(web_js_compile_a_hundred_thousand_branch_else_if_chain_without_recursing) {
  Heap h;
  std::u16string src = u"if (x) a;";
  for (int i = 0; i < 100000; ++i) src += u" else if (x) a;";
  src += u" else b";
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

TEST(web_js_compile_a_hundred_thousand_link_mixed_member_call_chain_without_recursing) {
  // `.`, `[]` et `()` alternés : UNE SEULE épine pour l'analyseur (gauche()),
  // donc une seule famille pour le compilateur.
  Heap h;
  std::u16string src = u"a";
  for (int i = 0; i < 33334; ++i) src += u".b[0](1)";
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

TEST(web_js_compile_a_break_out_of_a_let_block_pops_its_scope) {
  Heap h;
  const std::string d = dis(h, u"while (x) { let y = 1; break; }");
  // UN PushBlockScope, et le break émet son PopScope AVANT le Jump de sortie.
  const size_t push = d.find("PushBlockScope");
  const size_t pop = d.find("PopScope", push);
  const size_t saut = d.find("Jump ", pop);
  CHECK(push != std::string::npos);
  CHECK(pop != std::string::npos);
  CHECK(saut != std::string::npos);
}

// TÂCHE 8 : `for (let i…)` recopie son maillon APRÈS l'initialisation et
// AVANT CHAQUE mise à jour (ES2015 §13.7.4.8) -- un `continue` saute sur la
// copie ; `for (const …)` et `for (var …)` n'en ont pas.
TEST(web_js_compile_a_for_let_renews_its_scope_before_each_update_exactly) {
  Heap h;
  CHECK_EQ(dis(h, u"for (let i = 0; i < 2; i++) continue;"),
           std::string("PushBlockScope\nDeclLexical i let\nConst 0\nInitLexical i\nRenewBlockScope\n"
                       "GetName i\nConst 2\nLt\nJumpIfFalse 60\nJump 39\nRenewBlockScope\nGetName i\n"
                       "ToNumber\nDup\nInc\nSetName i\nPop\nPop\nJump 18\nPopScope\nEnd\n"));
  CHECK(dis(h, u"for (const k = 0; k < 1;) break;").find("RenewBlockScope") == std::string::npos);
  CHECK(dis(h, u"for (var j = 0; j < 1; j++) ;").find("RenewBlockScope") == std::string::npos);
}

TEST(web_js_compile_a_break_out_of_a_let_block_pops_its_scope_before_its_jump_exactly) {
  // ⚠️ Le cas précédent (celui du plan) est AVEUGLE : sans le PopScope du
  // break, il trouve celui de la FIN du bloc, puis le `Jump` de retour de la
  // boucle. Celui-ci fixe la séquence entière.
  Heap h;
  CHECK_EQ(dis(h, u"while (x) { let y = 1; break; }"),
           std::string("GetName x\nJumpIfFalse 39\nPushBlockScope\nDeclLexical y let\nConst 1\n"
                       "InitLexical y\nPopScope\nJump 39\nPopScope\nJump 0\nEnd\n"));
}

TEST(web_js_compile_a_labelled_break_across_a_for_in_drops_its_three_values) {
  // La boucle for-in tient `o clés i` sur la pile : un saut qui la TRAVERSE
  // les retire, sinon la pile de la boucle extérieure dérive.
  Heap h;
  CHECK_EQ(dis(h, u"a: while (1) { for (k in o) break a; }"),
           std::string("Const 1\nJumpIfFalse 48\nGetName o\nForInPrepare\nForInNext 40\nSetName k\n"
                       "Pop\nPop\nPop\nPop\nJump 48\nJump 16\nPop\nPop\nPop\nJump 0\nEnd\n"));
}

TEST(web_js_compile_calls_by_name_and_eval) {
  Heap h;
  CHECK_EQ(dis(h, u"f(x)"), std::string("GetNameCall f\nGetName x\nCall 1\nSetCompletion\nEnd\n"));
  CHECK_EQ(dis(h, u"eval(\"1\")"),
           std::string("GetNameCall eval\nConst \"1\"\nCallEval 1\nSetCompletion\nEnd\n"));
}

TEST(web_js_compile_try_catch_and_with_emit_their_scope_opcodes) {
  Heap h;
  CHECK_EQ(dis(h, u"try { a } catch (e) { b }"),
           std::string("TryBegin 17\nGetName a\nSetCompletion\nTryEnd\nJump 29\nPushCatchScope e\n"
                       "GetName b\nSetCompletion\nPopScope\nEnd\n"));
  CHECK_EQ(dis(h, u"with (o) x"),
           std::string("GetName o\nPushWith\nGetName x\nSetCompletion\nPopScope\nEnd\n"));
}

TEST(web_js_compile_a_function_body_follows_the_program_with_its_template) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"function f(a, b) { return a }", CompileMode::Program, in, err);
  REQUIRE(c != nullptr);
  CHECK_EQ(disassemble_for_tests(*c), std::string("End\nGetName a\nReturn\nUndef\nReturn\n"));
  REQUIRE_EQ(c->gabarits.size(), size_t(2));
  const FunctionTemplate& f = c->gabarits[1];
  CHECK_EQ(f.entree, 1u);
  REQUIRE(f.nom != nullptr);
  CHECK(f.nom->view() == u"f");
  REQUIRE_EQ(f.parametres.size(), size_t(2));
  CHECK(f.parametres[1]->view() == u"b");
}

TEST(web_js_compile_line_of_maps_a_pc_to_its_source_line) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"a;\n\nb;", CompileMode::Program, in, err);
  REQUIRE(c != nullptr);
  CHECK_EQ(c->line_of(0), 1u);    // GetName a
  CHECK_EQ(c->line_of(6), 3u);    // GetName b (après GetName a + SetCompletion)
}

TEST(web_js_compile_refuses_break_and_continue_without_a_target_by_name) {
  Heap h;
  CompileError e = erreur_de_compilation(h, u"x;\n  break;");
  CHECK(contient16(e.message, u"break"));
  CHECK_EQ(e.line, 2u);
  CHECK_EQ(e.col, 3u);
  e = erreur_de_compilation(h, u"switch (x) { case 1: continue; }");
  CHECK(contient16(e.message, u"continue"));
  e = erreur_de_compilation(h, u"while (x) { break nulle; }");
  CHECK(contient16(e.message, u"nulle"));
  CHECK_EQ(e.col, 13u);
  e = erreur_de_compilation(h, u"a: { while (x) continue a; }");
  CHECK(contient16(e.message, u"a"));
  // Une fonction est une frontière : la boucle extérieure n'est pas une cible.
  e = erreur_de_compilation(h, u"while (x) { (function () { break; }); }");
  CHECK(contient16(e.message, u"break"));
  CHECK(dis(h, u"a: { break a; }") != "ERREUR");
  CHECK(dis(h, u"a: b: while (x) { continue a; }") != "ERREUR");
}

TEST(web_js_compile_refuses_more_than_255_arguments_by_name) {
  Heap h;
  std::u16string src = u"f(0";
  for (int i = 1; i < 256; ++i) src += u",0";
  src += u")";
  const CompileError e = erreur_de_compilation(h, src);
  CHECK(contient16(e.message, u"255"));
}

TEST(web_js_compile_is_interrupted_by_its_own_poll_after_the_parse) {
  // La source compte ses consultations : l'analyse seule en fait P ; arrêter
  // à la P+1-ième tombe DANS le compilateur, qui doit l'entendre.
  std::u16string src = u"a";
  for (int i = 0; i < 20000; ++i) src += u"+a";
  size_t p = 0;
  {
    Interrupt in([&] { return false; });
    AstParser parser(src);
    Ast ast;
    ParseError perr;
    REQUIRE(parser.parse_program(ast, in, perr));
    p = in.polls_for_tests();
  }
  Heap h;
  size_t n = 0;
  Interrupt in([&] { return ++n > p; });
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) == nullptr);
  CHECK(err.interrupted);
  CHECK(n > p);
}

TEST(web_js_compile_reports_a_syntax_error_with_its_line) {
  Heap h;
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, u"var a = 1;\nvar = 2;", CompileMode::Program, in, err) == nullptr);
  CHECK_EQ(err.line, 2u);
  CHECK(!err.message.empty());
}

namespace {
struct RacineDeChunk final : RootSource {
  Cell* tenue = nullptr;
  void trace_roots(Tracer& t) override { t.trace(tenue); }
};
}  // namespace

TEST(web_js_a_rooted_chunk_keeps_its_constants_and_template_names_alive) {
  Heap h;
  RacineDeChunk r;
  h.add_root_source(&r);
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"var v = \"texte\"; function f(p) { var w; }", CompileMode::Program,
                               in, err);
  REQUIRE(c != nullptr);
  r.tenue = c;
  const size_t avant = h.cells_for_tests();
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(h.cells_for_tests(), avant);           // RIEN n'a été balayé
  CHECK(c->gabarits[1].nom->view() == u"f");      // sous ASan : un UAF si le nom a été balayé
  CHECK(c->gabarits[1].parametres[0]->view() == u"p");
  CHECK(c->gabarits[1].vars[0]->view() == u"w");
  r.tenue = nullptr;
  REQUIRE(h.collect_when_idle());
  CHECK_EQ(h.cells_for_tests(), size_t(0));       // le Chunk et tout ce qu'il tenait
  h.remove_root_source(&r);
}

// --- Tour de corrections 1 (revue de la tâche 6) -----------------------------

TEST(web_js_compile_a_continue_in_a_finally_copied_by_return_drops_the_return_value) {
  // `return 1` tient sa valeur au sommet pendant la copie du finally ; le
  // `continue` de cette copie doit la retirer (Pop) avant de sauter à
  // ForInNext, sinon la boucle reprend avec `o clés i 1`.
  Heap h;
  CHECK_EQ(dis(h, u"function f(o) { for (k in o) { try { return 1 } finally { continue } } }"),
           std::string("End\nGetName o\nForInPrepare\nForInNext 59\nSetName k\nPop\nTryBegin 47\n"
                       "Const 1\nTryEnd\nPop\nJump 7\nReturn\nTryEnd\nJump 7\nJump 54\nPop\nJump 7\n"
                       "Throw\nJump 7\nPop\nPop\nPop\nUndef\nReturn\n"));
}

TEST(web_js_compile_a_break_in_a_finally_copied_by_return_drops_the_inner_for_in_values_too) {
  // Entre le finally et le return, un for-in tient `o clés i` SOUS la valeur
  // de retour : le `break a` de la copie retire les QUATRE.
  Heap h;
  CHECK_EQ(dis(h, u"function f(o) { a: while (1) { try { for (k in o) { return 1 } } finally { break a } } }"),
           std::string("End\nConst 1\nJumpIfFalse 80\nTryBegin 68\nGetName o\nForInPrepare\nForInNext 54\n"
                       "SetName k\nPop\nConst 1\nTryEnd\nPop\nPop\nPop\nPop\nJump 80\nReturn\nJump 22\n"
                       "Pop\nPop\nPop\nTryEnd\nJump 80\nJump 75\nPop\nJump 80\nThrow\nJump 1\nUndef\nReturn\n"));
}

TEST(web_js_compile_nested_finally_duplication_ends_in_a_named_error_within_the_heap_ceiling) {
  // Chaque finally est recopié sur deux chemins : quarante niveaux, 2^40
  // copies. Le bytecode est CHARGÉ au tas pendant la compilation : le
  // plafond l'arrête, nommément, et le ~Heap vérifie la symétrie (Debug).
  Heap h(4u * 1024u * 1024u);
  std::u16string src;
  // L'imbrication DANS le finally : c'est lui qui est compilé deux fois.
  for (int i = 0; i < 40; ++i) src += u"try { a; } finally { ";
  src += u"b;";
  for (int i = 0; i < 40; ++i) src += u" }";
  // La source ne s'arrête jamais ; elle COMPTE : un poll pour 256
  // instructions émises. Une instruction fait au moins un octet, donc
  // s'arrêter au plafond de 4 Mio, c'est moins de 4 Mio / 256 polls -- une
  // borne propre au compilateur (64 Mio non chargés) en ferait seize fois plus.
  Interrupt in([] { return false; });
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) == nullptr);
  CHECK(contient16(err.message, u"bytecode"));
  CHECK(contient16(err.message, u"plafond"));
  CHECK(!err.interrupted);
  CHECK(err.heap);   // tour de corrections 1 de la tâche 7 : la machine en fait un Abort(Heap)
  CHECK(in.polls_for_tests() < (4u * 1024u * 1024u) / Interrupt::kPollInterval);
}

// Tâche 9 (décision du contrôleur, le mineur reporté de la tâche 6) : une
// fonction dans un `finally` est compilée UNE fois, quel que soit le nombre de
// copies du bloc -- un gabarit par nœud de fonction, réutilisé d'une copie à
// l'autre, et une seule remontée. Ici deux copies (fin normale, exception)
// plus une par `break` : avant, 1 + 3 × 2 gabarits et trois remontées de `h`.
TEST(web_js_compile_a_function_in_a_finally_gets_one_template_for_all_copies) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, u"for (;;) { try { break } finally { function hf(){ return 1 } var q = function(){}; } }",
                               CompileMode::Program, in, err);
  REQUIRE(c != nullptr);
  CHECK_EQ(c->gabarits.size(), size_t(3));            // le programme, hf, l'expression
  CHECK_EQ(c->gabarits[0].fonctions.size(), size_t(1));
  // Et dix finally imbriqués (1 024 copies du plus intérieur) : toujours deux gabarits.
  std::u16string src;
  for (int i = 0; i < 10; ++i) src += u"try { a; } finally { ";
  src += u"var g = function(){ return 2 };";
  for (int i = 0; i < 10; ++i) src += u" }";
  Chunk* c2 = Compiler::compile(h, src, CompileMode::Program, in, err);
  REQUIRE(c2 != nullptr);
  CHECK_EQ(c2->gabarits.size(), size_t(2));
}

TEST(web_js_compile_does_not_charge_its_bytecode_twice_when_sealing_the_chunk) {
  // Le bytecode est chargé PENDANT la compilation, puis new_chunk() charge le
  // montant final des mêmes vecteurs : sans rendre la première charge avant,
  // un script qui tient sous le plafond y échouerait faute du double.
  std::u16string src = u"a";
  for (int i = 0; i < 20000; ++i) src += u"+a";
  size_t vivants = 0;
  {
    Heap h;
    Interrupt in;
    CompileError err;
    REQUIRE(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
    vivants = h.live_bytes_for_tests();
  }
  Heap h(vivants + 1024);
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
}

// --- LA MACHINE (tâche 7) ------------------------------------------------------

// LE CAS D'OUVERTURE DU MODULE, littéral du §18.5.
TEST(web_js_eval_adds_two_numbers_without_a_document) {
  Heap tas;
  Vm vm(tas);
  Interrupt in;
  const Completion c = vm.eval(u"1+2", in);
  CHECK(c.kind == Completion::Kind::Normal);
  CHECK(c.value.js_type() == Type::Number);
  CHECK_EQ(c.value.as_number(), 3.0);
}
