// LA MACHINE À PILE (tâche 7 de la phase A du J3). Ce fichier n'inclut QUE
// harness.hpp, web/js/js.hpp et web/engine/interrupt.hpp (règle des tests de
// couches.py).
#include <chrono>
#include <cstdio>
#include <string>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
// Évalue et rend la valeur en texte : nombres, chaînes, booléens, et le NOM
// de l'erreur si l'évaluation lève (lu en données, sans appeler de JS).
std::string ev(Vm& vm, std::u16string_view src) {
  Interrupt in;
  const Completion c = vm.eval(src, in);
  auto texte = [](const Value& v) -> std::string {
    switch (v.js_type()) {
      case Type::Undefined: return "undefined";
      case Type::Null: return "null";
      case Type::Bool: return v.as_bool() ? "true" : "false";
      case Type::Number: {
        char b[64]; std::snprintf(b, sizeof b, "%.17g", v.as_number()); return b;
      }
      case Type::String: { std::string s; for (char16_t u : v.as_str()->view()) s += char(u); return s; }
      case Type::Object: return "[object]";
      case Type::Function: return "[function]";
    }
    return "?";
  };
  switch (c.kind) {
    case Completion::Kind::Normal: return texte(c.value);
    case Completion::Kind::Throw: return "THROW";
    case Completion::Kind::Interrupted: return "INTERRUPTED";
    case Completion::Kind::Abort: return "ABORT";
  }
  return "?";
}
}  // namespace

TEST(web_js_vm_runs_closures_and_recursion) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function fib(n){ return n < 2 ? n : fib(n-1) + fib(n-2) } fib(20)"),
           std::string("6765"));
  CHECK_EQ(ev(vm, u"function mk(){ var c = 0; return function(){ return ++c } }"
                  u" var f = mk(); f(); f(); f()"), std::string("3"));
}

TEST(web_js_vm_binds_this_for_a_method_call_and_global_for_a_plain_call) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 7, m: function(){ return this.n } }; o.m()"), std::string("7"));
  CHECK_EQ(ev(vm, u"var n = 9; function g(){ return this.n } g()"), std::string("9"));
}

TEST(web_js_vm_constructs_with_new_and_a_prototype) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function P(x){ this.x = x } P.prototype.dbl = function(){ return this.x*2 };"
                  u" new P(21).dbl()"), std::string("42"));
}

TEST(web_js_vm_concatenates_when_either_side_is_a_string) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"1 + '2'"), std::string("12"));
  CHECK_EQ(ev(vm, u"'a' + 1 + 2"), std::string("a12"));
  CHECK_EQ(ev(vm, u"1 + 2 + 'a'"), std::string("3a"));
}

TEST(web_js_vm_coerces_left_then_right_in_source_order) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var a = { valueOf: function(){ log += 'A'; return 1 } };"
                  u" var b = { valueOf: function(){ log += 'B'; return 2 } };"
                  u" a + b; a > b; a <= b; log"), std::string("ABABAB"));   // D.2 m26
}

TEST(web_js_vm_calls_a_getter_from_an_object_literal) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { get x(){ return 5 } }; o.x + 1"), std::string("6"));
}

TEST(web_js_vm_names_a_reference_error_and_typeof_does_not_throw) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"inconnu + 1"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"typeof inconnu"), std::string("undefined"));
}

TEST(web_js_vm_a_deep_recursion_is_a_range_error_not_a_crash) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ return f() } f()"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"1+1"), std::string("2"));       // la machine est réutilisable après
}

// REVIEW FOCUS N° 5 : la boucle infinie, Interrupted reprenable puis Aborted.
TEST(web_js_vm_an_infinite_loop_is_interruptible_then_aborted_by_its_budget) {
  Heap h;
  Vm vm(h);
  vm.set_max_steps_for_tests(1000000);
  int appels = 0;
  Interrupt in([&] { return ++appels == 3; });
  Completion c = vm.eval(u"while (true) {}", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(vm.in_flight());
  Interrupt in2;
  c = vm.resume(in2);
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Steps);
}

// REVIEW FOCUS N° 2 : un arrêt au milieu d'une instruction qui a DÉJÀ exécuté
// du JavaScript (une coercition) -- l'effet de bord n'est ni perdu ni rejoué.
TEST(web_js_vm_an_interrupted_instruction_replays_from_its_first_byte) {
  // Chaque tour fait UNE coercition (valueOf, qui incrémente n) au milieu
  // d'un Add. Un arrêt tombe souvent PENDANT le corps de valueOf, c'est-à-dire
  // pendant que l'Add de l'appelant attend son retour. Après reprises
  // successives, n doit valoir EXACTEMENT le nombre de tours : moins, une
  // conversion a été perdue ; plus, elle a été rejouée.
  const std::u16string src =
      u"var n = 0; var a = { valueOf: function(){ n++; return 10 } };"
      u" var x = 0; for (var i = 0; i < 1000; i++) x = a + 1; n";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };   // un arrêt toutes les ~3 consultations
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);                       // l'arrêt a bien eu lieu
  CHECK_EQ(c.value.as_number(), 1000.0);     // ni perdu (999) ni rejoué (1001 et plus)
}

TEST(web_js_vm_runs_its_campaign_under_gc_torture) {
  // REVIEW FOCUS N° 4 : la collecte à CHAQUE instruction, pendant les appels,
  // les coercitions et les accesseurs en vol. L'assertion EST le rapport ASan.
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"function fib(n){ return n < 2 ? n : fib(n-1) + fib(n-2) } fib(12)"),
           std::string("144"));
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ return {}.x || 3 } }; a + 'z'"),
           std::string("3z"));
  CHECK_EQ(ev(vm, u"var o = { get g(){ return [1,2,3] } }; o.g.length"), std::string("3"));
  CHECK_EQ(ev(vm, u"var s = ''; for (var i = 0; i < 50; i++) s = s + i; s.length"),
           std::string("90"));
  // Tâche 8 (étape 4 de son brief) : un `with`, un eval direct, une boucle
  // `for (let …)` -- le maillon de l'objet, le Chunk de l'eval tenu par sa
  // seule trame, les maillons recopiés tenus par les seules fermetures.
  CHECK_EQ(ev(vm, u"var w = { p: [5] }; var r; with (w) { r = p[0] + 1 } r"), std::string("6"));
  CHECK_EQ(ev(vm, u"function e(){ var q = [2]; return eval('var t = q[0] * 3; t + q.length') } e()"),
           std::string("7"));
  CHECK_EQ(ev(vm, u"var fs = []; for (let i = 0; i < 4; i++) fs[i] = function(){ return [i][0] };"
                  u" fs[1]() + fs[3]()"), std::string("4"));
  // Tâche 9 (étape 4 de son brief) : un try/finally -- l'exception tenue sur
  // la pile pendant la copie du finally, le maillon du catch --, et une
  // exception levée DEPUIS un valueOf, qui dépile la trame Recu en vol.
  CHECK_EQ(ev(vm, u"var t = ''; for (var i = 0; i < 5; i++) { try { if (i % 2) throw { v: [i] }; t += 'n' }"
                  u" catch (e) { t += e.v[0] } finally { t += [','][0] } } t"), std::string("n,1,n,3,n,"));
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ throw { m: ['v'] } } }; var r;"
                  u" try { r = a + 1 } catch (e) { r = e.m[0] + 'x' } r"), std::string("vx"));
  CHECK(h.collections_for_tests() - apres_amorce > 100);
}

// --- au-delà du plan : ce que la machine fait et que les cas ci-dessus ne
// --- touchent pas (chaque bloc nomme la règle qu'il tient).

namespace {
// La propriété PROPRE `nom` d'une valeur objet, lue en données. PAS de REQUIRE.
Value propre(Heap& h, const Value& v, std::u16string_view nom) {
  if (!v.is_object()) return Value::undefined();
  const Property* p = v.as_obj()->find_own(h.intern(nom));
  return p == nullptr ? Value::undefined() : p->value;
}
std::string utf16_en_ascii(const Value& v) {
  std::string s;
  if (v.is_string())
    for (char16_t u : v.as_str()->view()) s += u < 128 ? char(u) : '?';
  return s;
}
}  // namespace

// §6.4 : ToString d'un nombre, la plus courte qui se relit -- 2^-24 et 2^-44
// sont deux des 46 puissances de deux où « la première précision qui se
// relit » rend un chiffre de trop.
TEST(web_js_vm_writes_a_number_as_its_shortest_round_trip) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"0.1 + 0.2 + ''"), std::string("0.30000000000000004"));
  CHECK_EQ(ev(vm, u"0.3 + ''"), std::string("0.3"));
  CHECK_EQ(ev(vm, u"1e20 + ''"), std::string("100000000000000000000"));
  CHECK_EQ(ev(vm, u"1e21 + ''"), std::string("1e+21"));
  CHECK_EQ(ev(vm, u"1e-6 + ''"), std::string("0.000001"));
  CHECK_EQ(ev(vm, u"1e-7 + ''"), std::string("1e-7"));
  CHECK_EQ(ev(vm, u"-0 + ''"), std::string("0"));
  CHECK_EQ(ev(vm, u"0/0 + ''"), std::string("NaN"));
  CHECK_EQ(ev(vm, u"-1/0 + ''"), std::string("-Infinity"));
  CHECK_EQ(ev(vm, u"5e-324 + ''"), std::string("5e-324"));
  CHECK_EQ(ev(vm, u"9007199254740992 + ''"), std::string("9007199254740992"));
  CHECK_EQ(ev(vm, u"-123.456 + ''"), std::string("-123.456"));
  CHECK_EQ(ev(vm, u"var p = 1; for (var i = 0; i < 24; i++) p = p / 2; p + ''"),
           std::string("5.960464477539063e-8"));
  CHECK_EQ(ev(vm, u"var p = 1; for (var i = 0; i < 44; i++) p = p / 2; p + ''"),
           std::string("5.684341886080802e-14"));
  // L'aller-retour de TOUTES les puissances négatives (il ne teste pas la
  // longueur -- les deux lignes ci-dessus le font).
  CHECK_EQ(ev(vm, u"var p = 1, mauvais = 0; for (var i = 0; i < 1074; i++) { p = p / 2;"
                  u" if ((p + '') * 1 !== p) mauvais++ } mauvais + ',' + p"),
           std::string("0,5e-324"));
}

// REVUE FINALE DE LA PHASE A, I3 : LE CHEMIN ENTIER (|x| < 2^53, décimal
// exact) et ses bords -- le signe, la borne 2^53 qui passe par le chemin
// général, et les grands entiers qui ne sont plus exacts.
TEST(web_js_vm_writes_an_integer_number_by_its_exact_path) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"7 + ''"), std::string("7"));
  CHECK_EQ(ev(vm, u"-7 + ''"), std::string("-7"));
  CHECK_EQ(ev(vm, u"9007199254740991 + ''"), std::string("9007199254740991"));
  CHECK_EQ(ev(vm, u"-9007199254740991 + ''"), std::string("-9007199254740991"));
  CHECK_EQ(ev(vm, u"9007199254740994 + ''"), std::string("9007199254740994"));
  CHECK_EQ(ev(vm, u"123456789012345680000 + ''"), std::string("123456789012345680000"));
  CHECK_EQ(ev(vm, u"-1e21 + ''"), std::string("-1e+21"));
  CHECK_EQ(ev(vm, u"1.5 + ''"), std::string("1.5"));
  CHECK_EQ(ev(vm, u"-0.5 + ''"), std::string("-0.5"));
  CHECK_EQ(ev(vm, u"1e-300 * 1e-10 + ''"), std::string("1e-310"));
  CHECK_EQ(ev(vm, u"1.7976931348623157e308 + ''"), std::string("1.7976931348623157e+308"));
}

// I3, LE COÛT : ToString d'un nombre coûtait ~13 µs (17 précisions × 3
// candidats snprintf/strtod), soit ~11 fois la boucle qui ne convertit pas.
// Mesure en RAPPORT, pas en millisecondes (la charge de la machine s'annule) ;
// Release seulement -- sous ASan le rapport ne veut rien dire.
TEST(web_js_vm_writing_a_number_costs_about_the_loop_that_does_not) {
#ifdef NDEBUG
  Heap h;
  Vm vm(h);
  auto mesure = [&](std::u16string_view src) {
    double mn = 1e18;
    for (int k = 0; k < 3; ++k) {
      const auto a = std::chrono::steady_clock::now();
      if (ev(vm, src) == "THROW") return -1.0;
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
      if (ms < mn) mn = ms;
    }
    return mn;
  };
  const double sans = mesure(u"var s; for (var i = 0; i < 50000; i++) s = i + 0.5; s");
  const double avec = mesure(u"var s; for (var i = 0; i < 50000; i++) s = '' + (i + 0.5); s");
  std::printf("  BANC nombre -> texte : 50 000 tours %.1f ms, sans conversion %.1f ms (rapport %.2f)\n", avec,
              sans, avec / sans);
  CHECK(sans > 0);
  CHECK(avec < 5 * sans);   // l'ancienne recherche : ~11
#endif
}

// I3, L'AJOUT EN QUEUE : `a[i] = v` à i == a.length ne fabrique AUCUNE clé
// décimale. Le compte des cellules après un remplissage de 5 000 éléments
// est celui d'un remplissage de 10 (aucune collecte sous kSoftBytes : une
// clé fabriquée resterait comptée).
TEST(web_js_vm_appending_to_an_array_builds_no_key_string) {
  auto cellules = [](int n) {
    Heap h;
    Vm vm(h);
    const std::string src = "var a = []; for (var i = 0; i < " + std::to_string(n) + "; i++) a[i] = i; a.length";
    const std::u16string u(src.begin(), src.end());
    if (ev(vm, u) != std::to_string(n)) return size_t(0);
    if (h.collections_for_tests() != 0) return size_t(0);
    return h.cells_for_tests();
  };
  const size_t petit = cellules(10), grand = cellules(5000);
  CHECK(petit > 0);
  CHECK(grand > 0);
  CHECK(grand - petit < 10);
  // Le même ajout par a[a.length], et un ajout APRÈS un indice épars (le
  // chemin de la clé décimale, qui doit rester juste).
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var b = []; for (var i = 0; i < 100; i++) b[b.length] = i; b.length + ',' + b[99]"),
           std::string("100,99"));
  CHECK_EQ(ev(vm, u"var c = []; c[5] = 'e'; c[0] = 'z'; c[1] = 'u'; c.length + c[0] + c[1] + c[5]"),
           std::string("6zue"));
}

// LE CHEMIN RAPIDE D'AJOUT ET ecrire() S'ACCORDENT sur un tableau NON
// extensible qui porte une propriété éparse PROPRE de clé dense().size() :
// ecrire() l'écrit (elle existe, inscriptible), le chemin rapide l'ignorait.
// Aucun appelant JS de preventExtensions en phase A : le gel se pose en C++.
TEST(web_js_vm_appending_to_a_non_extensible_array_writes_its_own_sparse_index) {
  Heap h;
  Vm vm(h);
  Arr* a = h.new_array(vm.intrinsics().array_proto);
  REQUIRE(a != nullptr);
  REQUIRE(a->put_index(h, 0, Value::number(10)));
  REQUIRE(a->put_index(h, 5, Value::number(50)));   // épars : "5"
  // "1" ÉPARS alors que dense().size() == 1 : posé par add_own -- put_index(1) le
  // reprendrait dans la partie dense (la réabsorption de 12c).
  Str* un = h.new_string(u"1");
  REQUIRE(un != nullptr);
  REQUIRE(a->add_own(h, un, Value::number(11), kDefaultData));
  REQUIRE(a->dense().size() == 1u);
  a->prevent_extensions();
  REQUIRE(vm.global()->add_own(h, h.intern(u"gele"), Value::object(a), kWritable | kEnumerable));
  CHECK_EQ(ev(vm, u"gele[1] = 99; gele[1]"), std::string("99"));          // la propriété propre est écrite
  CHECK_EQ(ev(vm, u"gele[2] = 7; gele[2]"), std::string("undefined"));   // l'ajout, lui, reste ignoré
}

TEST(web_js_vm_converts_strings_to_numbers_by_the_grammar) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'3' * '4'"), std::string("12"));
  CHECK_EQ(ev(vm, u"' 12\\n' - 0"), std::string("12"));
  CHECK_EQ(ev(vm, u"'0x10' - 0"), std::string("16"));
  CHECK_EQ(ev(vm, u"'' - 0"), std::string("0"));
  CHECK_EQ(ev(vm, u"'-Infinity' - 0"), std::string("-inf"));
  CHECK_EQ(ev(vm, u"('1e' - 0) + ',' + ('inf' - 0) + ',' + ('0x1p3' - 0)"), std::string("NaN,NaN,NaN"));
  CHECK_EQ(ev(vm, u"1 == '1'"), std::string("true"));
  CHECK_EQ(ev(vm, u"null == undefined"), std::string("true"));
  CHECK_EQ(ev(vm, u"null == 0"), std::string("false"));
  CHECK_EQ(ev(vm, u"true == 1"), std::string("true"));
  CHECK_EQ(ev(vm, u"({ valueOf: function(){ return 2 } }) == 2"), std::string("true"));
  CHECK_EQ(ev(vm, u"'b' < 'a'"), std::string("false"));
  CHECK_EQ(ev(vm, u"'10' < '9'"), std::string("true"));     // deux chaînes : ordre des unités
  CHECK_EQ(ev(vm, u"(-7 >> 1) + ',' + (-7 >>> 28) + ',' + (1 << 31)"), std::string("-4,15,-2147483648"));
}

TEST(web_js_vm_reads_strings_and_arrays_without_wrapping_them) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abc'.length + 'abc'[1]"), std::string("3b"));
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; a[5] = 6; a.length + ',' + a[4] + ',' + a[5]"),
           std::string("6,undefined,6"));
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; a.length = 1; a.length + ',' + a[1]"), std::string("1,undefined"));
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; delete a[1]; a.length + ',' + a[1] + ',' + a[2] + ',' + (1 in a)"),
           std::string("3,undefined,3,false"));
  CHECK_EQ(ev(vm, u"var a = [1,,]; a.length"), std::string("2"));
  CHECK_EQ(ev(vm, u"undefined.x"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"null[0] = 1"), std::string("THROW"));
}

TEST(web_js_vm_calls_setters_and_getters_through_every_access_form) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { set x(v){ this.y = v * 2 } }; o.x = 4; o.y"), std::string("8"));
  CHECK_EQ(ev(vm, u"var o = { set x(v){ this.y = v * 3 } }; var r = (o['x'] = 5); r + ',' + o.y"),
           std::string("5,15"));
  CHECK_EQ(ev(vm, u"var o = { get x(){ return 7 } }; o['x'] + o.x"), std::string("14"));
  // `o.x++` lit UNE fois (GetProp), l'écriture sans mutateur est ignorée.
  CHECK_EQ(ev(vm, u"var n = 0; var o = { get x(){ return ++n } }; o.x++; n + ',' + o.x"),
           std::string("1,2"));
  // Un accesseur HÉRITÉ, et un mutateur absent : l'écriture est ignorée.
  CHECK_EQ(ev(vm, u"function P(){} P.prototype = { get v(){ return this.w + 1 } };"
                  u" var p = new P(); p.w = 1; p.v = 9; p.v"), std::string("2"));
}

TEST(web_js_vm_new_keeps_a_returned_object_and_ignores_a_returned_primitive) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function F(){ this.a = 1; return { z: 2 } } var f = new F(); f.z + ',' + f.a"),
           std::string("2,undefined"));
  CHECK_EQ(ev(vm, u"function G(){ this.a = 1; return 5 } new G().a"), std::string("1"));
  CHECK_EQ(ev(vm, u"function H(){} (new H() instanceof H) + ',' + ({} instanceof H)"),
           std::string("true,false"));
  CHECK_EQ(ev(vm, u"new (function(){ return 1 })().constructor === undefined"), std::string("false"));
  CHECK_EQ(ev(vm, u"var f = () => 1; new f()"), std::string("THROW"));
}

TEST(web_js_vm_a_named_function_expression_sees_its_own_name_only_inside) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var f = function g(n){ return n ? g(n - 1) + 1 : 0 }; f(5) + ',' + typeof g"),
           std::string("5,undefined"));
  CHECK_EQ(ev(vm, u"function k(a, a){ return a } k(1, 2)"), std::string("2"));   // le DERNIER gagne
  CHECK_EQ(ev(vm, u"function m(x){ var x; return x } m(3)"), std::string("3"));   // var n'écrase pas
  CHECK_EQ(ev(vm, u"function q(x){ function x(){} return typeof x } q(3)"), std::string("function"));
  CHECK_EQ(ev(vm, u"typeof function(){} + typeof null + typeof {} + typeof 'a'"),
           std::string("functionobjectobjectstring"));
}

TEST(web_js_vm_enumerates_for_in_keys_in_order_and_skips_deleted_ones) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = ''; var o = { a: 1, b: 2, c: 3 }; for (var k in o) s += k; s"), std::string("abc"));
  CHECK_EQ(ev(vm, u"var s = ''; var o = { a: 1, b: 2, c: 3 }; for (var k in o) { delete o.c; s += k } s"),
           std::string("ab"));
  CHECK_EQ(ev(vm, u"function P(){ this.own = 1 } P.prototype.inh = 2; var s = '';"
                  u" for (var k in new P()) s += k + ' '; s"), std::string("own inh "));
  CHECK_EQ(ev(vm, u"var s = ''; for (var k in [7, 8]) s += k; for (var k in 'xy') s += k;"
                  u" for (var k in null) s += 'N'; s"), std::string("0101"));
  CHECK_EQ(ev(vm, u"var s = ''; for (var k in function(){}) s += k; s"), std::string(""));   // prototype : non énumérable
}

// REVUE FINALE DE LA PHASE A, I4 : la partie dense d'un tableau n'est PAS
// fabriquée en clés par ForInPrepare. Un `for (k in a) break` sur 20 000
// éléments laisse le même nombre de cellules que sur 10 (aucune collecte
// sous kSoftBytes : des clés fabriquées resteraient comptées).
TEST(web_js_vm_for_in_over_a_large_array_does_not_build_its_keys_up_front) {
  auto cellules = [](int n) {
    Heap h;
    Vm vm(h);
    const std::string src = "var a = []; for (var i = 0; i < " + std::to_string(n) + "; i++) a[i] = i; 1";
    if (ev(vm, std::u16string(src.begin(), src.end())) != "1") return size_t(0);
    const size_t avant = h.cells_for_tests();
    if (ev(vm, u"var s = ''; for (var k in a) { s = k; break } s") != "0") return size_t(0);
    if (h.collections_for_tests() != 0) return size_t(0);
    return h.cells_for_tests() - avant;
  };
  const size_t petit = cellules(10), grand = cellules(20000);
  CHECK(petit > 0);
  CHECK(grand > 0);
  CHECK(grand < petit + 10);
}

// I4 : les indices paresseux gardent la sémantique -- l'ordre, un indice
// supprimé ou tronqué sauté, un indice AJOUTÉ pendant la boucle non visité
// (et la boucle FINIT), une chaîne, un tableau-prototype (le reliquat en
// bloc, dédoublonné contre les propriétés propres).
TEST(web_js_vm_for_in_synthesises_dense_indices_lazily_with_the_same_meaning) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [5, 6, 7, 8, 9]; a.x = 1; var s = ''; for (var k in a) s += k; s"),
           std::string("01234x"));
  CHECK_EQ(ev(vm, u"var a = [5, 6, 7, 8, 9]; var s = ''; for (var k in a) { if (k == 1) delete a[3]; s += k } s"),
           std::string("0124"));
  CHECK_EQ(ev(vm, u"var a = [5, 6, 7, 8, 9]; var s = ''; for (var k in a) { if (k == 0) a.length = 2; s += k } s"),
           std::string("01"));
  CHECK_EQ(ev(vm, u"var a = [5, 6]; var s = ''; for (var k in a) { a[a.length] = 0; s += k } s + ',' + a.length"),
           std::string("01,4"));
  CHECK_EQ(ev(vm, u"var s = ''; for (var k in 'abc') s += k; s"), std::string("012"));
  CHECK_EQ(ev(vm, u"function F(){} F.prototype = [1, 2, 3]; var o = new F(); o[0] = 5; o.y = 2;"
                  u" var s = ''; for (var k in o) s += k; s"), std::string("0y12"));
  CHECK_EQ(ev(vm, u"var a = [1, 2]; delete a[0]; var s = ''; for (var k in a) s += k; s"), std::string("1"));
}

// I4 : l'ensemble de dédoublonnage de ForInPrepare est CHARGÉ au tas (il
// ne l'était pas) : sous un plafond qui n'a pas la place de ~64 octets par
// nom, la boucle avorte nommément (Abort(Heap)) au lieu d'allouer hors compte.
TEST(web_js_vm_for_in_charges_its_dedup_set_to_the_heap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {}; for (var i = 0; i < 3000; i++) o['k' + i] = i; 1"), std::string("1"));
  const size_t vivants = h.live_bytes_for_tests();
  const char16_t* boucle = u"var n = 0; for (var k in o) n++; n";
  h.set_limits_for_tests(vivants + 400u * 1024u, vivants + 400u * 1024u);
  CHECK_EQ(ev(vm, boucle), std::string("3000"));
  h.set_limits_for_tests(vivants + 96u * 1024u, vivants + 96u * 1024u);
  CHECK_EQ(ev(vm, boucle), std::string("ABORT"));
  h.set_limits_for_tests(Heap::kSoftBytes, Heap::kHardBytes);
  CHECK_EQ(ev(vm, boucle), std::string("3000"));
}

// I4 : UNE clé examinée par instruction. Une clé sautée RÉEXÉCUTE ForInNext,
// donc le point de sûreté passe entre deux sauts : tronquer un tableau de
// N éléments pendant la boucle coûte ~N instructions, pas une instruction
// de N recherches (l'ancienne boucle interne : écart nul entre 10 et 1 000).
TEST(web_js_vm_for_in_skips_one_deleted_key_per_instruction) {
  auto points = [](int n) {
    Heap h;
    Vm vm(h);
    const std::string src = "var a = []; for (var i = 0; i < " + std::to_string(n) + "; i++) a[i] = i; 1";
    if (ev(vm, std::u16string(src.begin(), src.end())) != "1") return size_t(0);
    const size_t avant = vm.safepoints_for_tests();
    if (ev(vm, u"var n = 0; for (var k in a) { if (n++ == 0) a.length = 1 } n") != "1") return size_t(0);
    return vm.safepoints_for_tests() - avant;
  };
  const size_t petit = points(10), grand = points(1000);
  CHECK(petit > 0);
  CHECK(grand >= petit + 990);
  CHECK(grand <= petit + 1000);
}

TEST(web_js_vm_coerces_the_left_operand_of_in_and_computed_keys) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var k = { toString: function(){ return 'a' } }; k in { a: 1 }"), std::string("true"));
  CHECK_EQ(ev(vm, u"var k = { toString: function(){ return 'b' } }; var o = {}; o[k] = 3; o.b"),
           std::string("3"));
  CHECK_EQ(ev(vm, u"'a' in 1"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var t = { toString: function(){ return 'T' } }; `x${t}y`"), std::string("xTy"));
  // RÉÉCRIT EN PHASE B (11b) : Object.prototype.toString existe, `{} + ''` vaut
  // « [object Object] » (en phase A, Object.prototype était VIDE et le cas
  // attendait THROW). L'intention d'origine -- une conversion sans méthode
  // appelable lève -- est gardée par un objet dont les deux sont masquées.
  CHECK_EQ(ev(vm, u"var o = {}; o + ''"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"var o = { toString: 1, valueOf: 1 }; o + ''"), std::string("THROW"));
}

// §19.1 : une erreur porte son message ET sa ligne ; la SyntaxError d'une
// compilation est une exception (Throw), pas un Abort.
TEST(web_js_vm_names_its_errors_and_carries_their_line) {
  Heap h;
  Vm vm(h);
  Interrupt in;
  Completion c = vm.eval(u"var a = 1;\nvar b = 2;\ninconnu + 1", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.is_object());
  CHECK(c.value.as_obj()->prototype() == vm.intrinsics().error_proto[size_t(ErrorKind::ReferenceError)]);
  CHECK_EQ(utf16_en_ascii(propre(h, c.value, u"message")), std::string("inconnu n'est pas d?fini"));
  CHECK_EQ(propre(h, c.value, u"lineNumber").as_number(), 3.0);

  c = vm.eval(u"var x = ;", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.is_object());
  CHECK(c.value.as_obj()->prototype() == vm.intrinsics().error_proto[size_t(ErrorKind::SyntaxError)]);
  CHECK_EQ(propre(h, c.value, u"lineNumber").as_number(), 1.0);

  c = vm.eval(u"function f(){ return f() }\nf()", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.is_object());
  CHECK(c.value.as_obj()->prototype() == vm.intrinsics().error_proto[size_t(ErrorKind::RangeError)]);
  CHECK_EQ(utf16_en_ascii(propre(h, c.value, u"message")), std::string("pile d'ex?cution ?puis?e"));

  c = vm.eval(u"var o = {};\n\no.m()", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  // 12a : le refus nommé (§12.2) nomme l'appelé `o.m` -- la table latérale du Chunk.
  CHECK_EQ(utf16_en_ascii(propre(h, c.value, u"message")), std::string("`m` n'est pas une fonction"));
  CHECK_EQ(propre(h, c.value, u"lineNumber").as_number(), 3.0);

  c = vm.eval(u"throw 'brut'", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK_EQ(utf16_en_ascii(c.value), std::string("brut"));
  CHECK(!vm.in_flight());
  // Le nom vit sur le prototype : Error.prototype <- TypeError.prototype.
  const Obj* te = vm.intrinsics().error_proto[size_t(ErrorKind::TypeError)];
  CHECK(te->prototype() == vm.intrinsics().error_proto[size_t(ErrorKind::Error)]);
  CHECK(vm.intrinsics().error_proto[size_t(ErrorKind::Error)]->prototype() == vm.intrinsics().object_proto);
}

// Les globales d'un script sont celles du suivant : la phase C lira global().
TEST(web_js_vm_keeps_its_globals_from_one_script_to_the_next) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var q = 41; function inc(x){ return x + 1 }"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"inc(q)"), std::string("42"));
  CHECK_EQ(ev(vm, u"implicite = 3; delete q"), std::string("false"));   // var : non configurable
  CHECK_EQ(ev(vm, u"delete implicite"), std::string("true"));
  CHECK(vm.global()->find_own(h.intern(u"q")) != nullptr);
  CHECK(vm.global()->find_own(h.intern(u"implicite")) == nullptr);
}

// Une fabrique du tas qui rend nullptr -> Abort(Heap), jamais une cellule
// nulle dans une Value. Le tas reste PLEIN après l'abandon (aucune collecte
// dans l'instruction qui a échoué, §9.2) : c'est Vm::eval() qui, sous
// pression, collecte HORS exécution AVANT de compiler (collect_when_idle,
// §10.4 bis) -- AUCUN appel manuel ici (revue finale, I2 : sans lui, chaque
// eval suivant avortait à la compilation). Le refus d'allocation pose la
// pression même sous le seuil courant.
TEST(web_js_vm_aborts_on_the_heap_ceiling_and_stays_usable) {
  Heap h(4u * 1024u * 1024u);
  Vm vm(h);
  Interrupt in;
  Completion c = vm.eval(u"function f(){ var a = []; for (var i = 0; ; i++) a[i] = { n: i } } f()", in);
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Heap);
  CHECK(!vm.in_flight());
  CHECK_EQ(ev(vm, u"2 + 2"), std::string("4"));
  CHECK_EQ(ev(vm, u"var s = ''; for (var i = 0; i < 50; i++) s = s + i; s.length"), std::string("90"));
}

// REVUE FINALE DE LA PHASE A, C1 : avec des vivants AU-DESSUS du seuil doux,
// une boucle de N instructions fait O(1) collectes, pas ~N. Le seuil fixe en
// faisait une par instruction (mesuré : 120 010 pour 10 000 tours).
TEST(web_js_vm_a_live_set_above_the_soft_threshold_does_not_collect_every_instruction) {
  Heap h;
  h.set_limits_for_tests(64u * 1024u, Heap::kHardBytes);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var garde = []; for (var i = 0; i < 1000; i++) garde[i] = { n: i }; garde.length"),
           std::string("1000"));
  REQUIRE(h.live_bytes_for_tests() > 64u * 1024u);   // les vivants dépassent le seuil doux
  // Une boucle qui n'alloue pas : ~12 000 instructions. (Le seuil fixe y
  // collecte à chaque instruction : l'assertion rougit, pas le délai.)
  size_t avant = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var x = 0; for (var j = 0; j < 3000; j++) x = x + j; x"), std::string("4498500"));
  CHECK(h.collections_for_tests() - avant <= 2);
  // Une boucle qui alloue des déchets : des collectes, mais en nombre borné
  // par les octets alloués, pas par les instructions.
  avant = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"for (var j = 0; j < 3000; j++) { var d = { k: j } } j"), std::string("3000"));
  const size_t n = h.collections_for_tests() - avant;
  CHECK(n >= 1);
  CHECK(n <= 20);
}

// ============================================================================
// REVUE FINALE DE LA PHASE A, N1 -- COLLECTER ET REJOUER SUR REFUS (§9.2).
// Le seuil réarmé est mesuré pendant que les temporaires de pile vivent : il
// peut s'asseoir près du plafond, et une instruction qui alloue gros atteint
// le plafond avant tout point de sûreté. Une instruction refusée AVANT tout
// effet visible est rembobinée ; le point de sûreté collecte ; elle se
// réexécute. Une seule fois : un second refus est un vrai Abort(Heap).
// ============================================================================

// LE SCÉNARIO MESURÉ PAR LA REVUE (46 Mio vivants, temporaires de 10 Mio sous
// un plafond de 64 Mio : Abort(Heap) au lieu de 2,5-3,1 s), À L'ÉCHELLE 1/16
// : 2,9 Mio vivants, des temporaires de 640 Kio -- plus grands que
// (plafond - vivants) / 2 --, plafond 4 Mio.
TEST(web_js_vm_big_temporaries_over_a_large_live_set_collect_on_refusal_and_complete) {
  Heap h;
  h.set_limits_for_tests(2u * 1024u * 1024u, 4u * 1024u * 1024u);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = 'x'; while (s.length < 65536) s = s + s; var big = [];"
                  u" for (var i = 0; i < 17; i++) big[i] = s + i; var x = s + s; x = x + x; x = x + s;"
                  u" x.length"),
           std::string("327680"));
  CHECK(h.live_bytes_for_tests() > 2900u * 1024u);   // les vivants : big, s, x
  const size_t avant = vm.retries_for_tests();
  // 40 × (327 680 + longueur de k) : 10 k d'un chiffre, 30 de deux.
  CHECK_EQ(ev(vm, u"var n = 0; for (var k = 0; k < 40; k++) { n += (x + k).length } n"),
           std::string("13107270"));
  CHECK(vm.retries_for_tests() > avant);   // c'est bien le rejeu qui a sauvé la boucle
  CHECK_EQ(ev(vm, u"var n = 0; for (var k = 0; k < 40; k++) { n += (x + k).length } n"),
           std::string("13107270"));
}

// UN VRAI PLAFOND RESTE UN Abort(Heap) : des vivants qui grandissent sans fin.
// Le rejeu a lieu (une fois par instruction refusée), la collecte ne libère
// rien d'utile, le second refus avorte. Le budget de pas borne un rejeu qui
// ne s'arrêterait pas : il rendrait Abort(Steps), pas Abort(Heap).
TEST(web_js_vm_a_live_set_that_truly_exceeds_the_ceiling_still_aborts_on_the_heap) {
  Heap h;
  h.set_limits_for_tests(2u * 1024u * 1024u, 4u * 1024u * 1024u);
  Vm vm(h);
  vm.set_max_steps_for_tests(50000);
  Interrupt in;
  const Completion c = vm.eval(u"var s = 'x'; while (s.length < 4096) s = s + s;"
                               u" var garde = []; for (var i = 0; ; i++) garde[i] = s + i", in);
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Heap);
  CHECK(vm.retries_for_tests() >= 1);
  CHECK(!vm.in_flight());
}

namespace {
// LE BANC DU REFUS : un tas dont le seuil doux ÉGALE le plafond. La pression
// ne vient alors QUE d'un refus : CHAQUE collecte de la boucle est un rejeu.
// Chaque compteur compte un effet de bord -- un effet rejoué le fait monter,
// un effet perdu le fait descendre :
//  - g, c : l'accesseur valueOf, puis la méthode qu'il rend (étapes 1 et 2
//    d'une conversion : `recu` est consommé entre les deux) ;
//  - ecrit : le mutateur d'un SetProp ;
//  - cles : le for-in paresseux (le curseur n'avance qu'après la clé faite ;
//    dix clés : les premières tombent dans l'ombre de la charge transitoire
//    de ForInPrepare, qui prendrait le refus à leur place) ;
//  - evals : l'eval direct, COMPILÉ au milieu de l'instruction ;
//  - wf : l'appel par `with` dont la fonction vient d'un accesseur (GetNameCall
//    pousse la base AVANT l'appel interne, et la retire sur un échec).
// `tour` alloue la MÊME chose à chaque tour (pas de déchet variable).
const char16_t kBancDuRefusPrep[] =
    u"var g = 0, c = 0, ecrit = 0, cles = 0, evals = 0, wf = 0, t = 0;"
    u" var a = { get valueOf(){ g++; return function(){ c++; return 1 } } };"
    u" var o = { set p(v){ ecrit++ } };"
    u" var w = { get f(){ return function(){ wf++ } } };"
    u" var dix = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9];"
    u" function tour(i){ t = t + (a + 1); o.p = 'x' + i; for (var k in dix) cles++;"
    u" eval('evals++'); with (w) f() }";
const char16_t kBancDuRefusTotaux[] = u"g + ',' + c + ',' + ecrit + ',' + cles + ',' + evals + ',' + wf + ',' + t";

std::string totaux_attendus(int n) {
  const std::string k = std::to_string(n);
  return k + ',' + k + ',' + k + ',' + std::to_string(10 * n) + ',' + k + ',' + k + ',' + std::to_string(2 * n);
}
}  // namespace

// AUCUN EFFET DE BORD REJOUÉ NI PERDU, OÙ QUE TOMBE LE REFUS. Le mur est
// posé à `marge + delta` octets au-dessus des vivants. La marge couvre le
// Chunk de la boucle et les temporaires d'un tour (à 4 Kio, 19 positions sur
// 512 avortaient APRÈS leur rejeu : un vrai plafond, mesuré). delta balaie,
// par pas de 24 octets, plus qu'un tour entier d'allocations (~4,6 Kio
// mesurés) : le PREMIER refus tombe donc tour à tour sur chaque allocation
// du corps d'au moins 24 octets -- toutes : la plus petite, une clé d'un
// chiffre, en fait 34 (sizeof(Str) = 32, mesuré) --
// la fermeture rendue par l'accesseur, la trame de la méthode, celle du
// mutateur, la clé du for-in, le Chunk de l'eval, la trame de f… Sans le
// balayage, un mur périodique ne frappait que huit sites (mesuré), jamais la
// trame de la méthode : `recu` perdu au rejeu passait inaperçu.
TEST(web_js_vm_a_refused_allocation_replays_no_side_effect_wherever_it_lands) {
  constexpr size_t kMarge = 6144, kBalayage = 5120, kPas = 24;
  constexpr int kTours = 4;   // 4 × 4,6 Kio > marge + balayage + un tour
  size_t rejeux = 0;
  int faux = 0;
  for (size_t delta = 0; delta < kBalayage; delta += kPas) {
    Heap h;
    Vm vm(h);
    CHECK_EQ(ev(vm, kBancDuRefusPrep), std::string("undefined"));
    const size_t mur = h.live_bytes_for_tests() + kMarge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, u"for (var i = 0; i < " + std::u16string(1, char16_t(u'0' + kTours)) + u"; i++) tour(i); " + std::u16string(kBancDuRefusTotaux));
    if (r != totaux_attendus(kTours)) {
      if (faux++ == 0) std::printf("    [banc du refus] delta=%zu : %s\n", delta, r.c_str());
    }
    rejeux += vm.retries_for_tests();
  }
  CHECK_EQ(faux, 0);
  CHECK(rejeux >= kBalayage / kPas);   // au moins un rejeu par position du mur
  std::printf("    [banc du refus] %zu positions, %zu rejeux\n", kBalayage / kPas, rejeux);
}

namespace {
// LE BANC LARGE : ce que le banc du refus ne touche pas. Un tour fait : New
// (+ `arguments`), un bloc `let` et ses fermetures par tour, un catch, l'erreur
// allouée par lever(), `delete a[i]`, la clé convertie d'un op_elem (set puis
// get), l'opérande droit d'une addition dont la gauche vient d'un accesseur,
// InitProp/InitGetter d'un littéral, In, et remonter() par eval direct ET
// indirect (fonction + var). Chaque compteur monte d'un par effet : rejoué il
// monte trop, perdu il manque.
const char16_t kBancLargePrep[] =
    u"var gb=0,cb=0,t2=0,ks=0,ek=0,ks2=0,gk=0,nc=0,nz=0,ce=0,lj=0,da=0,oq=0,ev2=0,ev3=0,sc=0,inn=0,cl=0;"
    u" var b = { get valueOf(){ gb++; return function(){ cb++; return 1 } } };"
    u" var kk = { toString: function(){ ks++; return 'kx' } };"
    u" var kk2 = { toString: function(){ ks2++; return 'ky' } };"
    u" var ko = { set kx(v){ ek++ }, get ky(){ gk++; return 3 } };"
    u" function C(p, q){ nc++; this.z = arguments.length }"
    u" function tour2(i){ t2 = t2 + (1 + b); ko[kk] = i; var r = ko[kk2]; var x = new C(i, i); nz += x.z;"
    u" try { null.x } catch (e) { ce++ }"
    u" for (let j = 0; j < 2; j++) { lj++; var f = function(){ return j }; cl += f() }"
    u" var arr = [1,2,3,4,5]; delete arr[1]; if (arr[2] === 3 && arr.length === 5 && !(1 in arr)) da++;"
    u" var ol = { get q(){ return 1 }, r: i }; oq += ol.q;"
    u" eval('function hh(){ return 1 } var vv = 1; ev2 += hh()');"
    u" (0, eval)('function gh(){ return 1 } var gv; ev3 += gh()');"
    u" if ('abc'[1] === 'b') sc++; if ('kx' in ko) inn++; }";
const char16_t kBancLargeTotaux[] =
    u"gb+','+cb+','+t2+','+ks+','+ek+','+ks2+','+gk+','+nc+','+nz+','+ce+','+lj+','+da+','+oq+','+ev2+','+ev3+','+sc+','+inn+','+cl";

std::string totaux_larges(int n) {
  // gb cb t2 ks ek ks2 gk nc nz ce lj da oq ev2 ev3 sc inn cl
  const int k[] = {1, 1, 2, 1, 1, 1, 1, 1, 2, 1, 2, 1, 1, 1, 1, 1, 1, 1};
  std::string r;
  for (int m : k) r += (r.empty() ? "" : ",") + std::to_string(m * n);
  return r;
}
}  // namespace

// LE MUR BALAYÉ SUR LE BANC LARGE : aucun résultat faux, aucun abort, et des
// rejeux. Mur = vivants + marge + delta (seuil doux = plafond : la pression ne
// vient que d'un refus). La marge est celle qui évite le vrai plafond ; delta
// balaie plus d'un tour entier d'allocations.
TEST(web_js_vm_a_refused_allocation_replays_no_side_effect_on_the_wide_bench) {
  constexpr size_t kMarge = 24576, kBalayage = 6144, kPas = 96;
  constexpr int kTours = 4;
  size_t rejeux = 0, positions = 0;
  int faux = 0, aborts = 0;
  for (size_t delta = 0; delta < kBalayage; delta += kPas, ++positions) {
    Heap h;
    Vm vm(h);
    CHECK_EQ(ev(vm, kBancLargePrep), std::string("undefined"));
    const size_t mur = h.live_bytes_for_tests() + kMarge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, u"for (var i = 0; i < " + std::u16string(1, char16_t(u'0' + kTours)) +
                                     u"; i++) tour2(i); " + std::u16string(kBancLargeTotaux));
    if (r.rfind("ABORT", 0) == 0) {
      if (aborts++ == 0) std::printf("    [banc large] abort delta=%zu : %s\n", delta, r.c_str());
    } else if (r != totaux_larges(kTours)) {
      if (faux++ == 0) std::printf("    [banc large] delta=%zu : %s\n", delta, r.c_str());
    }
    rejeux += vm.retries_for_tests();
  }
  CHECK_EQ(faux, 0);
  CHECK_EQ(aborts, 0);
  CHECK(rejeux > 0);
  std::printf("    [banc large] %zu positions, %zu rejeux\n", positions, rejeux);
}

namespace {
// UN ARRÊT À CHAQUE COLLECTE DE REJEU : une source de racines dont le passage
// arme l'arrêt de l'Interrupt en cours -- SEULEMENT si le compteur de rejeux de
// la Vm a bougé depuis son dernier passage (refus_du_tas() l'incrémente AVANT le
// point de sûreté qui collecte). Une collecte SANS refus (une allocation qui
// remplit le tas pile jusqu'au mur : pressure() est `live >= seuil`) est comptée
// à part et ne coupe rien -- le banc ne dépend plus des octets (ronde 1 de 12a,
// M1). Le point de sûreté collecte AVANT son test d'arrêt (§9.2) : l'arrêt
// tombe sur le point de sûreté MÊME de la collecte. N'enracine rien.
struct Couperet final : RootSource {
  const Vm* vm = nullptr;
  Interrupt* in = nullptr;
  size_t vu = 0, coups_rejeu = 0, coups_hors_rejeu = 0;
  void armer(const Vm& v, Interrupt& i) {
    vm = &v;
    in = &i;
    vu = v.retries_for_tests();
  }
  void trace_roots(Tracer&) override {
    if (in == nullptr || vm == nullptr) return;
    if (vm->retries_for_tests() == vu) {
      ++coups_hors_rejeu;
      return;
    }
    vu = vm->retries_for_tests();
    in->request_stop();
    ++coups_rejeu;
  }
};
}  // namespace

// LE REJEU ET L'INTERRUPTION : sur le banc du refus, le Couperet arrête la
// machine sur le point de sûreté de CHAQUE rejeu -- entre le Retry et la
// réexécution. resume() réexécute alors
// l'instruction (rejeu_ survit à l'arrêt : la collecte est faite), et le
// résultat reste exact. Déterministe : pas de coïncidence à espérer.
TEST(web_js_vm_a_retry_and_an_interruption_neither_lose_nor_replay_an_effect) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, kBancDuRefusPrep), std::string("undefined"));
  const size_t mur = h.live_bytes_for_tests() + 16u * 1024u;   // un mur toutes les ~4 tours
  h.set_limits_for_tests(mur, mur);
  Couperet couperet;
  h.add_root_source(&couperet);
  const size_t rejeux_avant = vm.retries_for_tests();
  Interrupt in;
  couperet.armer(vm, in);
  Completion c = vm.eval(u"for (var i = 0; i < 300; i++) tour(i); " + std::u16string(kBancDuRefusTotaux), in);
  size_t reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite;
    couperet.in = &suite;
    c = vm.resume(suite);
  }
  couperet.in = nullptr;
  h.remove_root_source(&couperet);
  REQUIRE(c.kind == Completion::Kind::Normal);
  std::string s;
  if (c.value.is_string())
    for (char16_t u : c.value.as_str()->view()) s += char(u);
  CHECK_EQ(s, totaux_attendus(300));
  const size_t rejeux = vm.retries_for_tests() - rejeux_avant;
  CHECK(rejeux > 50);
  // UN ARRÊT PAR REJEU, et rien d'autre : chaque rejeu a eu son point de sûreté
  // coupé, et chaque reprise vient d'un rejeu. (Une collecte sans refus est tolérée.)
  CHECK_EQ(couperet.coups_rejeu, rejeux);
  CHECK_EQ(reprises, rejeux);
  std::printf("    [rejeu x interruption] %zu rejeux, %zu reprises, %zu collectes sans refus\n", rejeux, reprises,
              couperet.coups_hors_rejeu);
  h.set_limits_for_tests(Heap::kSoftBytes, Heap::kHardBytes);
}

// UN VRAI PLAFOND, COUPÉ À CHAQUE REJEU, AVORTE QUAND MÊME : rejeu_ survit à
// l'arrêt (la collecte faite pour l'instruction l'a été AVANT le test
// d'arrêt). S'il s'effaçait à la reprise, chaque resume() offrirait un rejeu
// neuf, la collecte couperait encore, et le script ne finirait jamais.
TEST(web_js_vm_a_true_ceiling_aborts_even_when_every_retry_is_interrupted) {
  Heap h;
  // Seuil doux = plafond : seul un refus fait collecter, donc couper.
  h.set_limits_for_tests(4u * 1024u * 1024u, 4u * 1024u * 1024u);
  Vm vm(h);
  Couperet couperet;
  h.add_root_source(&couperet);
  Interrupt in;
  couperet.armer(vm, in);
  Completion c = vm.eval(u"var s = 'x'; while (s.length < 4096) s = s + s;"
                         u" var garde = []; for (var i = 0; ; i++) garde[i] = s + i", in);
  size_t reprises = 0;
  while (c.kind == Completion::Kind::Interrupted && reprises < 1000) {
    ++reprises;
    Interrupt suite;
    couperet.in = &suite;
    c = vm.resume(suite);
  }
  couperet.in = nullptr;
  h.remove_root_source(&couperet);
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Heap);
  CHECK(vm.retries_for_tests() >= 1);
  CHECK_EQ(reprises, vm.retries_for_tests());   // chaque rejeu a été coupé, et rien d'autre
  CHECK(reprises < 1000);
}

// LA COMPILATION DE Vm::eval() REFUSÉE SOUS LE SEUIL : des déchets laissés par
// le script précédent, aucune pression (le seuil doux égale le plafond), et
// un littéral qui ne tient qu'une fois les déchets rendus. eval() collecte
// (collect_when_idle) et recompile, une fois.
TEST(web_js_vm_eval_collects_and_recompiles_once_when_compilation_is_refused) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var garde = 1; garde"), std::string("1"));
  const size_t mur = h.live_bytes_for_tests() + 256u * 1024u;
  h.set_limits_for_tests(mur, mur);
  CHECK_EQ(ev(vm, u"for (var i = 0; i < 2000; i++) { var d = { i: i } } i"), std::string("2000"));
  REQUIRE(!h.pressure());
  const size_t libre = mur - h.live_bytes_for_tests();
  REQUIRE(libre < 128u * 1024u);   // les déchets tiennent plus de la moitié de la marge
  const size_t n = libre / 2 + 4096;   // 2 octets par unité : plus que `libre`
  CHECK_EQ(ev(vm, u"'" + std::u16string(n, u'y') + u"'.length"), std::to_string(n));
  h.set_limits_for_tests(Heap::kSoftBytes, Heap::kHardBytes);
}

// Une compilation interrompue n'est PAS reprenable (§8) : rien en vol.
TEST(web_js_vm_an_interrupted_compilation_leaves_nothing_in_flight) {
  Heap h;
  Vm vm(h);
  std::u16string src;
  for (int i = 0; i < 2000; ++i) src += u"x = 1;";
  Interrupt in([] { return true; });
  const Completion c = vm.eval(src, in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(!vm.in_flight());
  Interrupt in2;
  CHECK(vm.resume(in2).kind == Completion::Kind::Normal);
}

// §10.3 : la campagne AU-DELÀ du plan rejouée elle aussi en mode torture --
// un mutateur et un accesseur en vol, un `new`, une expression de fonction
// nommée (son maillon propre), un for-in (le tableau de clés tenu par la
// pile), une erreur levée (son objet et sa ligne), une clé calculée convertie.
TEST(web_js_vm_runs_the_extra_campaign_under_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var o = { set x(v){ this.y = [v, v] } }; o['x'] = 4; o.y[1]"), std::string("4"));
  CHECK_EQ(ev(vm, u"function P(x){ this.x = { v: x } } P.prototype.g = function(){ return this.x.v };"
                  u" new P('a').g() + new P('b').g()"), std::string("ab"));
  CHECK_EQ(ev(vm, u"var f = function g(n){ return n ? g(n - 1) + 'x' : '' }; f(5)"), std::string("xxxxx"));
  CHECK_EQ(ev(vm, u"var s = ''; var q = { a: {}, b: {}, c: {} }; for (var k in q) { delete q.c; s += k } s"),
           std::string("ab"));
  CHECK_EQ(ev(vm, u"var k = { toString: function(){ return 'z' + {}.w } }; var o = {}; o[k] = 1;"
                  u" for (var n in o) n"), std::string("zundefined"));
  // (Pas la récursion profonde ici : 32 768 trames tracées à CHAQUE
  // instruction font une campagne quadratique de plusieurs minutes.)
  CHECK_EQ(ev(vm, u"function r(n){ return n ? r(n - 1) : null.x } r(20)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var t = { valueOf: function(){ return 2 } }; (t == 2) + ',' + (3 > t) + `${1.5}`"),
           std::string("true,true1.5"));
  // Tour de corrections 1 : la méthode rendue par un accesseur valueOf ne vit
  // que dans `recu` entre l'accesseur et son appel -- une collecte tombe là.
  CHECK_EQ(ev(vm, u"var a = { get valueOf(){ return function(){ return [3][0] } } }; a * 2"),
           std::string("6"));
  CHECK(h.collections_for_tests() - apres_amorce > 200);   // 249 mesurées
}

// UN point de sûreté PAR INSTRUCTION (§9.2) : `1+2` en exécute cinq --
// Const, Const, Add, SetCompletion, End.
TEST(web_js_vm_passes_one_safepoint_per_instruction) {
  Heap h;
  Vm vm(h);
  // 12a : l'amorce s'exécute DANS le constructeur, par la même boucle -- ses
  // points de sûreté sont comptés avant ; seul l'écart dit ceux du script.
  const size_t avant = vm.safepoints_for_tests();
  CHECK_EQ(ev(vm, u"1+2"), std::string("3"));
  CHECK_EQ(vm.safepoints_for_tests() - avant, size_t(5));
}

// §9.1 : la pile d'opérandes est un tableau de TAILLE FIXE ; la remplir est une
// RangeError rattrapable, jamais une écriture au-delà. Le garde de push_frame
// (sp + 64 à l'entrée d'une trame) ne suffit pas : UNE trame peut empiler
// 250 niveaux d'appels imbriqués à 254 arguments (64 000 cases) sans pousser
// de trame -- d'où le garde par instruction d'executer(), que seul ce cas
// distingue (700 trames de g à trois cases, puis l'expression).
TEST(web_js_vm_a_frame_that_fills_the_operand_stack_is_a_range_error) {
  std::u16string s = u"function f(){ return 0 } function g(d){ return d ? g(d - 1) : ";
  for (int i = 0; i < 250; ++i) {
    s += u"f(";
    for (int k = 0; k < 254; ++k) s += u"1,";
  }
  s += u"0";
  for (int i = 0; i < 250; ++i) s += u")";
  s += u" } g(700)";
  Heap h;
  Vm vm(h);
  Interrupt in;
  const Completion c = vm.eval(s, in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.is_object());
  CHECK(c.value.as_obj()->prototype() == vm.intrinsics().error_proto[size_t(ErrorKind::RangeError)]);
  CHECK(!vm.in_flight());
  CHECK_EQ(ev(vm, u"1+1"), std::string("2"));
}

// --- tour de corrections 1 ------------------------------------------------------

// §19.1 et décision 3 : un tas plein PENDANT LA COMPILATION est un Abort(Heap),
// pas une SyntaxError -- les deux chemins du compilateur : une chaîne qui ne
// s'alloue pas (epuise) et le bytecode qui ne se charge pas (reserver).
// ⚠️ Il reste 2 Kio LIBRES : assez pour que make_error() réussisse. Un tas
// PLEIN rendait déjà Abort, par l'échec de make_error -- un cas aveugle.
TEST(web_js_vm_a_full_heap_during_compilation_is_an_abort_not_a_syntax_error) {
  Heap h(2u * 1024u * 1024u);
  Vm vm(h);
  const size_t libre = 2u * 1024u * 1024u - h.live_bytes_for_tests() - 2048;
  REQUIRE(h.charge(libre));
  Interrupt in;
  Completion c = vm.eval(u"'" + std::u16string(4000, u'x') + u"'", in);   // new_string échoue
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Heap);
  std::u16string somme = u"1";
  for (int i = 0; i < 2000; ++i) somme += u"+1";                         // aucune chaîne :
  c = vm.eval(somme, in);                                                 // le bytecode ne se charge pas
  CHECK(c.kind == Completion::Kind::Abort);
  CHECK(c.cause == AbortCause::Heap);
  CHECK_EQ(ev(vm, u"(1 + 2) + ''"), std::string("3"));   // ce qui tient compile toujours
  h.decharge(libre);
}

// ES5.1 §8.12.8 : [[DefaultValue]] fait un [[Get]] de valueOf/toString -- un
// ACCESSEUR est appelé, puis la fonction qu'il rend. Chacun une fois, dans
// l'ordre de la source, la gauche entière avant la droite.
TEST(web_js_vm_calls_a_valueof_defined_by_an_accessor_once_per_conversion) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = '';"
                  u" var a = { get valueOf(){ log += 'a'; return function(){ log += 'A'; return 1 } } };"
                  u" var b = { get valueOf(){ log += 'b'; return function(){ log += 'B'; return 2 } } };"
                  u" var r = (a + b) + ',' + (a < b) + ',' + (b <= a); r + ',' + log"),
           std::string("3,true,false,aAbBaAbBbBaA"));
  // valueOf rend un objet : on passe à toString, accesseur lui aussi.
  CHECK_EQ(ev(vm, u"var log = ''; var o = { valueOf: function(){ log += 'v'; return {} },"
                  u" get toString(){ log += 't'; return function(){ log += 'T'; return 'x' } } };"
                  u" var r = o + ''; r + log"), std::string("xvtT"));
  // Clé calculée et unaire : le même mécanisme.
  CHECK_EQ(ev(vm, u"var k = { get toString(){ return function(){ return 'p' } } }; var o = { p: 4 };"
                  u" o[k] + -{ get valueOf(){ return function(){ return 1 } } }"), std::string("3"));
  // Un accesseur qui rend une non-fonction : l'essai suivant, puis TypeError.
  CHECK_EQ(ev(vm, u"({ get valueOf(){ return 1 }, toString: function(){ return 'S' } }) + ''"),
           std::string("S"));
  CHECK_EQ(ev(vm, u"({ get valueOf(){ return 1 }, get toString(){ return 2 } }) + ''"), std::string("THROW"));
}

// La même chose sous le harnais de reprise : ni l'accesseur ni l'appel ne sont
// rejoués ni perdus quand un arrêt tombe entre les deux.
TEST(web_js_vm_an_accessor_valueof_is_neither_lost_nor_replayed_across_interruptions) {
  const std::u16string src =
      u"var g = 0, c = 0; var a = { get valueOf(){ g++; return function(){ c++; return 10 } } };"
      u" var x = 0; for (var i = 0; i < 1000; i++) x = a + 1; g + ',' + c";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);
  std::string s;
  if (c.value.is_string())
    for (char16_t u : c.value.as_str()->view()) s += char(u);
  CHECK_EQ(s, std::string("1000,1000"));
}

// ES5.1 §10.5 étape 5.e : une déclaration de fonction globale ne remplace pas
// une propriété NON configurable qui n'est pas une donnée inscriptible et
// énumérable (TypeError) ; une propriété configurable devient {inscriptible,
// énumérable, NON configurable}.
TEST(web_js_vm_a_global_function_declaration_respects_existing_bindings) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function undefined(){}"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"typeof undefined"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"implicite = 1"), std::string("1"));       // configurable
  CHECK_EQ(ev(vm, u"function implicite(){ return 2 } implicite() + ',' + delete implicite"),
           std::string("2,false"));
  const Property* p = vm.global()->find_own(h.intern(u"implicite"));
  REQUIRE(p != nullptr);
  CHECK(p->flags == (kWritable | kEnumerable));
  // Une `var` d'un script précédent : non configurable, mais donnée
  // inscriptible et énumérable -- la redéclaration est permise.
  CHECK_EQ(ev(vm, u"var w = 1"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"function w(){} typeof w"), std::string("function"));
}

// `delete a[i]` qui manque de tas ne laisse PAS la queue à moitié recopiée :
// tout ce qui peut échouer est alloué et réservé avant la première copie.
TEST(web_js_an_array_hole_that_fails_on_the_heap_ceiling_leaves_the_array_intact) {
  Heap h(1u * 1024u * 1024u);
  Arr* a = h.new_array(nullptr);
  REQUIRE(a != nullptr);
  for (uint32_t i = 0; i < 200; ++i) REQUIRE(a->put_index(h, i, Value::number(i)));
  const size_t libre = 1u * 1024u * 1024u - h.live_bytes_for_tests() - 3000;   // quelques clés, pas toutes
  REQUIRE(h.charge(libre));
  CHECK(!a->remove_index(h, 0));
  CHECK_EQ(a->dense().size(), size_t(200));
  CHECK_EQ(a->own_count(), size_t(0));
  h.decharge(libre);
}

// ============================================================================
// TÂCHE 8 -- les portées : trois natures de maillon, `with`, `let`/`const`,
// `eval` direct, `arguments` lié.
// ============================================================================

// LES QUATRE DIVERGENCES DE C4 (§5.4 de la spec), un cas par ligne du tableau.
TEST(web_js_vm_a_declared_variable_survives_delete) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var x = 1; (delete x) + ',' + typeof x"), std::string("false,number"));
}

TEST(web_js_vm_an_outer_variable_named_tostring_is_not_shadowed_by_a_scope_prototype) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var toString = 42; function f(){ return function(){ return toString }() } f()"),
           std::string("42"));
}

TEST(web_js_vm_a_call_resolved_through_with_receives_the_object_as_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 'o', f: function(){ return this.n } }; var r; with (o) { r = f() } r"),
           std::string("o"));
}

TEST(web_js_vm_with_sees_inherited_properties) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function P(){} P.prototype.h = 9; var r; with (new P()) { r = h } r"),
           std::string("9"));
}

// ⚠️ DÉFAUT DU BRIEF CORRIGÉ (rapport de la tâche 8) : le brief attendait
// `typeof w` == "undefined" DANS g, juste après l'eval indirect. Or l'eval
// indirect déclare `w` sur l'objet GLOBAL, que la chaîne de g atteint :
// `typeof w` y vaut "number" (node 20 : `number`). La ligne prouve désormais
// « pas local » par une `var w` LOCALE que l'eval indirect ne touche pas.
TEST(web_js_vm_direct_eval_declares_in_the_callers_scope_and_indirect_eval_globally) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ eval('var z = 5'); return z } f()"), std::string("5"));
  CHECK_EQ(ev(vm, u"typeof z"), std::string("undefined"));          // pas fuité au global
  CHECK_EQ(ev(vm, u"function g(){ var e = eval; var w = 1; e('var w = 6'); return w } g()"),
           std::string("1"));                                        // indirect : PAS local…
  CHECK_EQ(ev(vm, u"w"), std::string("6"));                          // …mais global
  CHECK_EQ(ev(vm, u"eval('1; 2; 3')"), std::string("3"));            // valeur de complétion
  CHECK_EQ(ev(vm, u"eval(42)"), std::string("42"));                  // non-chaîne : rendue telle quelle
  CHECK_EQ(ev(vm, u"var y = 1; eval('var y = 2'); delete y"), std::string("false"));
  CHECK_EQ(ev(vm, u"eval('var z2 = 1'); delete z2"), std::string("true"));   // §10.5 : configurable
}

TEST(web_js_vm_a_syntax_error_in_eval_is_catchable_later_and_throws_now) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"eval('var = ;')"), std::string("THROW"));
}

TEST(web_js_vm_arguments_is_joined_to_the_parameters) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a){ arguments[0] = 5; return a } f(1)"), std::string("5"));
  CHECK_EQ(ev(vm, u"function g(a){ a = 3; return arguments[0] } g(1)"), std::string("3"));
  CHECK_EQ(ev(vm, u"function k(a){ return arguments.length } k(1, 2, 3)"), std::string("3"));
  CHECK_EQ(ev(vm, u"function m(a){ return eval('arguments[0]') } m(42)"), std::string("42"));  // D.2 m30
  CHECK_EQ(ev(vm, u"function o(){ return (() => arguments[0])() } o(7)"), std::string("7"));
}

TEST(web_js_vm_let_has_a_temporal_dead_zone_and_const_refuses_assignment) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"{ x; let x = 1 }"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"const c = 1; c = 2"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"let a = 1; { let a = 2 } a"), std::string("1"));
}

TEST(web_js_vm_a_for_let_gives_each_iteration_its_own_binding) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var fs = {}; for (let i = 0; i < 3; i++) fs[i] = function(){ return i };"
                  u" fs[0]() + fs[1]() + fs[2]()"), std::string("3"));
  CHECK_EQ(ev(vm, u"var gs = {}; for (var j = 0; j < 3; j++) gs[j] = function(){ return j };"
                  u" gs[0]() + gs[1]() + gs[2]()"), std::string("9"));   // `var` : UNE liaison
}

TEST(web_js_vm_an_arrow_keeps_the_this_of_its_creation) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { n: 4, f: function(){ return (() => this.n)() } }; o.f()"),
           std::string("4"));
}

// --- au-delà du brief -------------------------------------------------------

namespace {
// Le MESSAGE de l'erreur levée par `src` (lu en données), ou "PAS D'ERREUR".
std::string message_de(Heap& h, Vm& vm, std::u16string_view src) {
  Interrupt in;
  const Completion c = vm.eval(src, in);
  if (c.kind != Completion::Kind::Throw) return "PAS D'ERREUR";
  return utf16_en_ascii(propre(h, c.value, u"message"));
}
// Le prototype de l'erreur levée par `src` est-il celui de `k` ?
bool leve(Heap& h, Vm& vm, std::u16string_view src, ErrorKind k) {
  (void)h;
  Interrupt in;
  const Completion c = vm.eval(src, in);
  return c.kind == Completion::Kind::Throw && c.value.is_object() &&
         c.value.as_obj()->prototype() == vm.intrinsics().error_proto[size_t(k)];
}
}  // namespace

// ⚠️ LE CAS `toString` DU BRIEF ÉTAIT AVEUGLE EN PHASE A : Object.prototype y
// était VIDE, un maillon déclaratif qui en hériterait n'y trouvait aucun
// `toString` à masquer. La phase B a posé un `toString` (11b) ; on le
// REMPLACE par 7 et on rejoue la divergence : sans le prototype NUL des
// maillons déclaratifs ET leur recherche propre, la fonction imbriquée lit
// Object.prototype.toString (7) au lieu de la variable externe (42).
// RÉÉCRIT EN 11b (rupture planifiée) : la phase A le PLANTAIT par add_own, qui
// ne vérifie pas l'unicité de la clé -- après l'installation du natif, deux clés
// `toString`, un résultat indéfini. Une écriture de CHAMP, licite dans un test
// hors instruction (`set_own_value` ne naît qu'en 12a).
TEST(web_js_vm_an_outer_variable_survives_a_tostring_planted_on_object_prototype) {
  Heap h;
  Vm vm(h);
  Property* p = vm.intrinsics().object_proto->find_own(h.intern(u"toString"));
  REQUIRE(p != nullptr);
  p->value = Value::number(7);
  CHECK_EQ(ev(vm, u"var toString = 42; function f(){ return function(){ return toString }() } f()"),
           std::string("42"));
  CHECK_EQ(ev(vm, u"function g(){ let valueOf = 1; { return toString } } g()"), std::string("42"));
  // Un maillon `with` cherche, LUI, avec la chaîne de prototypes (§5.4).
  CHECK_EQ(ev(vm, u"var r; with ({}) { r = toString } r"), std::string("7"));
}

// `with` : null/undefined -> TypeError ; une primitive est ENVELOPPÉE (ToObject,
// ES5.1 §12.10 ; le refus temporaire de la phase A est retiré par la tâche 11a
// de la phase B) ; l'écriture, la suppression, le mutateur et l'accesseur
// passent par l'objet ; le maillon est retiré à la sortie.
TEST(web_js_vm_with_reads_writes_and_deletes_through_its_object) {
  Heap h;
  Vm vm(h);
  CHECK(leve(h, vm, u"with (null) {}", ErrorKind::TypeError));
  CHECK(leve(h, vm, u"with (undefined) {}", ErrorKind::TypeError));
  CHECK_EQ(ev(vm, u"var lg; with ('ab') { lg = length } lg"), std::string("2"));
  CHECK_EQ(ev(vm, u"var o = { a: 1 }; var a = 'g'; with (o) { a = 2 } o.a + ',' + a"), std::string("2,g"));
  CHECK_EQ(ev(vm, u"var p = { b: 1 }; var r; with (p) { r = delete b } r + ',' + ('b' in p)"),
           std::string("true,false"));
  CHECK_EQ(ev(vm, u"var s = { set v(x){ this.w = x * 2 } }; with (s) { v = 4 } s.w"), std::string("8"));
  CHECK_EQ(ev(vm, u"var q = { get f(){ var self = this; return function(){ return this === self } } };"
                  u" var r; with (q) { r = f() } r"), std::string("true"));
  CHECK_EQ(ev(vm, u"var t = { n: 1 }; var n = 5; with (t) {} n"), std::string("5"));
  CHECK_EQ(ev(vm, u"var u = [7, 8]; var r; with (u) { r = length } r"), std::string("2"));
}

// Un accesseur atteint PAR UN MAILLON `with` est un appel INTERNE : un arrêt
// qui tombe pendant le getter (lecture nue, ou appelé de GetNameCall) ne le
// rejoue pas et ne le perd pas.
TEST(web_js_vm_a_with_accessor_is_neither_lost_nor_replayed_across_interruptions) {
  const std::u16string src =
      u"var g = 0, c = 0; var o = { get v(){ g++; return 1 }, get f(){ g++; return function(){ c++; return this } } };"
      u" var x = 0; with (o) { for (var i = 0; i < 500; i++) { x = x + v; if (f() !== o) x = -1e9 } }"
      u" g + ',' + c + ',' + x";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  CHECK(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);
  CHECK_EQ(utf16_en_ascii(c.value), std::string("1000,500,500"));
}

// let/const : la zone morte vaut pour typeof ; `const` lève une TypeError ;
// une boucle `for (let …)` renouvelle sa liaison aussi sur `continue`.
TEST(web_js_vm_let_and_const_follow_block_rules) {
  Heap h;
  Vm vm(h);
  CHECK(leve(h, vm, u"{ typeof y; let y }", ErrorKind::ReferenceError));
  CHECK(leve(h, vm, u"{ y = 1; let y }", ErrorKind::ReferenceError));
  CHECK(leve(h, vm, u"{ const k = 1; k = 2 }", ErrorKind::TypeError));
  CHECK_EQ(ev(vm, u"{ const k2 = 1; k2 + 1 }"), std::string("2"));
  // Une redéclaration DANS UN BLOC (le maillon lexical du programme a son
  // propre refus, à l'entrée) : sans ce refus, add_own poserait DEUX
  // propriétés de même clé dans le maillon.
  CHECK(leve(h, vm, u"{ let d1 = 1; const d1 = 2 }", ErrorKind::SyntaxError));
  CHECK(leve(h, vm, u"function fd(p){ let p = 1 } fd()", ErrorKind::SyntaxError));
  CHECK_EQ(ev(vm, u"function f(){ let a = 1; { let a = 2; a = 3 } return a } f()"), std::string("1"));
  CHECK_EQ(ev(vm, u"var fs = {}; for (let i = 0; i < 4; i++) { if (i % 2) continue; fs[i] = function(){ return i } }"
                  u" fs[0]() + ',' + fs[2]()"), std::string("0,2"));
  CHECK_EQ(ev(vm, u"var cs = {}; for (let i = 0; i < 3; i++) { cs[i] = function(){ return i }; continue }"
                  u" cs[0]() + cs[1]() + cs[2]()"), std::string("3"));   // `continue` passe par la copie
  CHECK_EQ(ev(vm, u"var hs = {}; for (let i = 0; i < 3; i++) { hs[i] = function(){ return i }; i += 0 }"
                  u" hs[0]() + hs[1]() + hs[2]()"), std::string("3"));
  CHECK_EQ(ev(vm, u"var s = ''; for (const k in { a: 1, b: 2 }) s += k; s"), std::string("ab"));
  // La copie APRÈS L'INITIALISATION : une fermeture créée dans
  // l'initialisation garde le maillon d'init, que le corps du 1er tour ne
  // touche pas (ES2015 §13.7.4.8 ; node 20 : 0).
  CHECK_EQ(ev(vm, u"var fi; for (let i = 0, g = function(){ return i }; i < 1; i++) { fi = g; i += 10 } fi()"),
           std::string("0"));
}

// Le maillon LEXICAL DU PROGRAMME (décision du contrôleur, la spec se tait) :
// UN maillon déclaratif par Vm, entre l'objet global et le code, PARTAGÉ d'un
// script au suivant ; une redéclaration lève une SyntaxError À L'ENTRÉE, avant
// toute instruction -- rien n'est déclaré si une seule liaison est refusée.
TEST(web_js_vm_top_level_let_lives_in_one_shared_lexical_layer) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"let tl = 1; const tc = 2; tl + tc"), std::string("3"));
  CHECK_EQ(ev(vm, u"tl = tl + 10; tl + tc"), std::string("13"));      // visible du script suivant
  CHECK(vm.global()->find_own(h.intern(u"tl")) == nullptr);            // PAS une propriété globale
  CHECK_EQ(ev(vm, u"function lit(){ return tl } lit()"), std::string("11"));
  CHECK(leve(h, vm, u"let tl = 5", ErrorKind::SyntaxError));            // déjà dans le maillon
  CHECK(leve(h, vm, u"var tl", ErrorKind::SyntaxError));                // var sur une lexicale
  CHECK(leve(h, vm, u"function tc(){}", ErrorKind::SyntaxError));       // fonction sur une lexicale
  CHECK_EQ(ev(vm, u"var gv = 1"), std::string("undefined"));
  CHECK(leve(h, vm, u"let gv = 2", ErrorKind::SyntaxError));            // var globale (non configurable)
  CHECK(leve(h, vm, u"let undefined = 2", ErrorKind::SyntaxError));
  CHECK(leve(h, vm, u"let dd = 1; let dd = 2", ErrorKind::SyntaxError));
  CHECK(leve(h, vm, u"var vl; let vl", ErrorKind::SyntaxError));
  // ATOMIQUE : `ok1` n'est pas déclarée, la redéclaration de `tl` a tout refusé.
  CHECK(leve(h, vm, u"let ok1 = 1; let tl = 2", ErrorKind::SyntaxError));
  CHECK_EQ(ev(vm, u"typeof ok1"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"let ok1 = 4; ok1"), std::string("4"));
  // Une globale IMPLICITE (configurable) se laisse masquer par une lexicale.
  CHECK_EQ(ev(vm, u"impl = 1; 0"), std::string("0"));
  CHECK_EQ(ev(vm, u"let impl = 2; impl"), std::string("2"));
  CHECK_EQ(ev(vm, u"tl"), std::string("11"));
}

// eval : this, portée de bloc de l'appelant, `with`, fonctions déclarées,
// let propre à l'eval, appel sans argument, `new eval`, eval par valueOf,
// et le maillon lexical du programme.
TEST(web_js_vm_eval_runs_in_the_callers_context) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = { f: function(){ return eval('this') === o } }; o.f()"), std::string("true"));
  CHECK_EQ(ev(vm, u"function f(){ let q = 2; { let r = 3; return eval('q + r') } } f()"), std::string("5"));
  CHECK_EQ(ev(vm, u"var r; with ({ kw: 9 }) { r = eval('kw') } r"), std::string("9"));
  CHECK_EQ(ev(vm, u"function f2(){ eval('function hh(){ return 4 }'); return hh() } f2() + ',' + typeof hh"),
           std::string("4,undefined"));
  CHECK_EQ(ev(vm, u"eval('let e1 = 1; e1') + ',' + typeof e1"), std::string("1,undefined"));
  CHECK_EQ(ev(vm, u"eval()"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"eval(\"eval('1 + 1')\")"), std::string("2"));
  CHECK(leve(h, vm, u"new eval('1')", ErrorKind::TypeError));
  CHECK_EQ(ev(vm, u"var vo = { valueOf: eval }; '' + (vo + 1)"), std::string("NaN"));
  CHECK_EQ(ev(vm, u"function f3(){ eval('var dz = 1'); return (delete dz) + ',' + typeof dz } f3()"),
           std::string("true,undefined"));
  CHECK_EQ(ev(vm, u"let lx = 1; 0"), std::string("0"));
  CHECK(leve(h, vm, u"eval('var lx = 2')", ErrorKind::SyntaxError));
  CHECK_EQ(ev(vm, u"eval('lx + 1')"), std::string("2"));
  CHECK_EQ(ev(vm, u"(function(){ var e = eval; return e('lx') })()"), std::string("1"));   // indirect : le maillon lexical
  CHECK(leve(h, vm, u"eval('x x')", ErrorKind::SyntaxError));
  // Le message est celui de l'ANALYSEUR (le refus « arrive à la tâche 8 »
  // était lui aussi une SyntaxError : sans le message, ce cas restait vert).
  CHECK_EQ(message_de(h, vm, u"eval('var = ;')"), std::string("nom de variable attendu"));
}

// Un eval sous le harnais de reprise : un arrêt pendant la COMPILATION de
// l'eval (non reprenable, §8) rejoue CallEval, qui recompile -- sans effet de
// bord ; un arrêt pendant son CORPS reprend à l'instruction exacte.
TEST(web_js_vm_an_eval_is_neither_lost_nor_replayed_across_interruptions) {
  const std::u16string src =
      u"var n = 0; function f(){ var m = 0; for (var i = 0; i < 300; i++) eval('m++; n++'); return m }"
      u" f() + ',' + n";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  CHECK(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);
  CHECK_EQ(utf16_en_ascii(c.value), std::string("300,300"));
}

// `arguments` (ES5.1 §10.6) : callee, au-delà des paramètres (non lié),
// moins d'arguments que de paramètres, delete qui délie, paramètres en double
// (le DERNIER est lié), un paramètre nommé `arguments`, for-in, et une
// fonction qui ne le mentionne pas n'en construit pas.
TEST(web_js_vm_arguments_follows_the_mapping_rules) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ return arguments.callee === f } f()"), std::string("true"));
  CHECK_EQ(ev(vm, u"function f(a){ arguments[1] = 9; return arguments[1] + ',' + a } f(1, 2)"),
           std::string("9,1"));
  CHECK_EQ(ev(vm, u"function f(a, b){ arguments[1] = 5; return b } f(1)"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"function f(a){ delete arguments[0]; arguments[0] = 7; return a + ',' + arguments[0] } f(1)"),
           std::string("1,7"));
  CHECK_EQ(ev(vm, u"function f(a){ delete arguments[0]; a = 4; return arguments[0] } f(1)"),
           std::string("undefined"));
  CHECK_EQ(ev(vm, u"function f(a, a){ arguments[0] = 9; arguments[1] = 8; return a } f(1, 2)"), std::string("8"));
  // L'indice 0 n'est PAS lié (son homonyme à droite l'est) : l'écrire ne
  // touche pas `a` (node 20 : 8,9).
  CHECK_EQ(ev(vm, u"function f(a, a){ arguments[1] = 8; arguments[0] = 9; return a + ',' + arguments[0] } f(1, 2)"),
           std::string("8,9"));
  CHECK_EQ(ev(vm, u"function f(arguments){ return arguments } f(3)"), std::string("3"));
  CHECK_EQ(ev(vm, u"function f(){ var s = ''; for (var k in arguments) s += k; return s } f(5, 6)"),
           std::string("01"));
  CHECK_EQ(ev(vm, u"function f(){ return typeof arguments } f()"), std::string("object"));
  CHECK_EQ(ev(vm, u"function f(a){ var g = () => { arguments[0] = 2 }; g(); return a } f(1)"), std::string("2"));
  CHECK_EQ(ev(vm, u"function f(a){ return (delete arguments) + ',' + typeof arguments } f(1)"),
           std::string("false,object"));
}

// §10.3 : la portée de la tâche 8 sous collecte à CHAQUE instruction -- un
// maillon `with` (l'objet de l'utilisateur tenu par le maillon), un eval
// direct (son Chunk tenu par SA trame seule), une boucle `for (let …)` (les
// maillons recopiés tenus par les fermetures), et `arguments` (son maillon et
// ses noms liés, tenus par l'objet seul).
TEST(web_js_vm_runs_the_scope_campaign_under_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var r = ''; with ({ a: [1, 2], get b(){ return { c: 'x' } } }) { r = a[1] + b.c } r"),
           std::string("2x"));
  CHECK_EQ(ev(vm, u"function f(){ var s = 'p'; return eval('var t = s + [9][0]; t') + t } f()"),
           std::string("p9p9"));
  CHECK_EQ(ev(vm, u"var fs = []; for (let i = 0; i < 5; i++) fs[i] = function(){ return i * 10 };"
                  u" fs[0]() + fs[4]()"), std::string("40"));
  CHECK_EQ(ev(vm, u"function g(a, b){ return function(){ arguments; return g2 }; function g2(){} }"
                  u" function h(a){ var ar = arguments; return function(){ ar[0] = ar[0] + 'z'; return a } }"
                  u" var k = h('q'); k(); k()"), std::string("qzz"));
  CHECK_EQ(ev(vm, u"let lt = { v: 3 }; eval('lt.v') + (function(){ var e = eval; return e('lt.v') })()"),
           std::string("6"));
  // Un `arguments` qui SURVIT à sa trame et à son script, `callee` retiré :
  // le maillon du paramètre et le NOM lié (`pz`, cité par aucun opcode) ne
  // sont plus tenus que par l'objet lui-même (object.hpp, Args).
  CHECK_EQ(ev(vm, u"var ar = (function(pz){ var x = arguments; delete x.callee; return x })('q'); 0"),
           std::string("0"));
  CHECK_EQ(ev(vm, u"var t = ''; for (var i = 0; i < 3; i++) { ar[0] = ar[0] + [i][0]; t = ar[0] } t"),
           std::string("q012"));
  CHECK(h.collections_for_tests() - apres_amorce > 200);   // 249 mesurées
}

// --- tour de corrections 1 de la tâche 8 ------------------------------------

// ES5.1 §11.2.3 : la BASE de la référence (l'objet du `with`) est fixée AVANT
// GetValue. Un getter qui se supprime lui-même ne doit pas changer le `this`
// de l'appel : une seconde recherche après son retour ne trouverait plus `f`
// dans le maillon `with`, et donnerait le global (node 20 : true).
TEST(web_js_vm_a_call_through_with_keeps_its_base_when_the_getter_deletes_itself) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o2 = { get f(){ delete o2.f; return function(){ return this === o2 } } };"
                  u" var rr; with (o2) { rr = f() } rr"), std::string("true"));
}

// Annexe B.3.3 : une fonction déclarée dans un bloc n'est PAS remontée dans la
// fonction englobante quand une déclaration lexicale de même nom l'en
// empêcherait -- elle reste liée dans son bloc. Et ES2015 §9.2.12 étape 18 :
// un corps qui déclare `let arguments` n'a pas d'objet `arguments`. Valeurs de
// node 20.
TEST(web_js_vm_a_block_function_is_not_hoisted_over_a_lexical_of_the_same_name) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ { function g(){} } let g = 1; return g } f()"), std::string("1"));
  CHECK_EQ(ev(vm, u"{ function bf(){} } let bf = 1; bf"), std::string("1"));
  CHECK_EQ(ev(vm, u"function fa(){ let arguments = 1; return arguments } fa(5)"), std::string("1"));
  CHECK_EQ(ev(vm, u"function f2(){ var r; { let k = 5; function g(){ return k + 2 } r = g() } let g = 1; return r + g }"
                  u" f2()"), std::string("8"));
  CHECK_EQ(ev(vm, u"function f4(){ let g = 1; { { function g(){ return 9 } } } return g } f4()"), std::string("1"));
  // La remontée ORDINAIRE d'une fonction de bloc tient toujours.
  CHECK_EQ(ev(vm, u"function f3(){ { function g(){ return 2 } } return g() } f3()"), std::string("2"));
  CHECK_EQ(ev(vm, u"{ function bh(){ return 3 } } bh()"), std::string("3"));
}

// --- tâche 9 : les exceptions -------------------------------------------------

TEST(web_js_vm_catches_what_it_throws_and_runs_finally_on_every_exit) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"try { throw 1 } catch (e) { e + 1 }"), std::string("2"));
  CHECK_EQ(ev(vm, u"var l = ''; try { l += 'a' } finally { l += 'b' } l"), std::string("ab"));
  CHECK_EQ(ev(vm, u"function f(){ try { return 'r' } finally { log = 'f' } } var log; f() + log"),
           std::string("rf"));
  CHECK_EQ(ev(vm, u"var n = 0; for (var i = 0; i < 3; i++) { try { if (i == 1) break } finally { n++ } } n"),
           std::string("2"));
  CHECK_EQ(ev(vm, u"function g(){ try { throw 1 } finally { return 'gagne' } } g()"),
           std::string("gagne"));          // un return dans finally l'emporte
}

TEST(web_js_vm_catches_its_own_type_errors_and_range_errors) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"try { undefined.x } catch (e) { 'attrape' }"), std::string("attrape"));
  CHECK_EQ(ev(vm, u"function f(){ return f() } try { f() } catch (e) { 'pile' }"), std::string("pile"));
  CHECK_EQ(ev(vm, u"try { inconnu } catch (e) { e.message.length > 0 }"), std::string("true"));
}

TEST(web_js_vm_an_exception_unwinds_through_a_pending_coercion) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ throw 'v' } };"
                  u" try { a + 1 } catch (e) { e }"), std::string("v"));
  CHECK_EQ(ev(vm, u"1 + 1"), std::string("2"));   // la pile et les trames sont propres après
  // Une SECONDE coercition, dans le même script puis au script suivant
  // (node 20 : v5, puis 5). ⚠️ ELLE NE DISCRIMINE PAS la mutation (b) du
  // brief (étape/recu non remis à zéro sur la trame qui rattrape) : la
  // cible du catch est un PushCatchScope, qui rend Step::Next, et la boucle
  // remet l'étape à zéro AVANT la coercition suivante -- l'étape restée en
  // vol est effacée par la première instruction du catch, pas par la
  // garde. Le cas qui la discrimine est
  // web_js_vm_the_catching_frame_abandons_its_pending_instruction.
  CHECK_EQ(ev(vm, u"var c = { valueOf: function(){ return 4 } }; var r;"
                  u" try { a + 1 } catch (e) { r = e } r + (c + 1)"), std::string("v5"));
  CHECK_EQ(ev(vm, u"c + 1"), std::string("5"));
}

TEST(web_js_vm_describes_an_uncaught_exception_without_calling_javascript) {
  Heap h;
  Vm vm(h);
  Interrupt in;
  Completion c = vm.eval(u"throw { name: 'X', message: 'm' }", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK(vm.describe_exception(c.value) == u"X: m");
  c = vm.eval(u"var calls = 0; throw { get message(){ calls++; return 'piege' } }", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  (void)vm.describe_exception(c.value);
  CHECK_EQ(ev(vm, u"calls"), std::string("0"));       // AUCUN accesseur appelé
  c = vm.eval(u"undefined.x", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK(vm.describe_exception(c.value).find(u"TypeError") == 0);
}

// --- au-delà du brief ---------------------------------------------------------

// Les replis de describe_exception, chacun nommé : le nom HÉRITÉ (d'un
// prototype d'erreur) est lu ; un accesseur ou une non-chaîne ne l'est pas ;
// une primitive est décrite en données ; ES5.1 §15.11.4.4 pour les vides.
TEST(web_js_vm_describe_exception_falls_back_on_what_it_cannot_read_as_data) {
  Heap h;
  Vm vm(h);
  Interrupt in;
  auto decrire = [&](std::u16string_view src) {
    const Completion c = vm.eval(src, in);
    if (c.kind != Completion::Kind::Throw) return std::u16string(u"PAS LEVÉ");
    return vm.describe_exception(c.value);
  };
  CHECK(decrire(u"inconnu") == u"ReferenceError: inconnu n'est pas défini");
  CHECK(decrire(u"throw { message: 'seul' }") == u"Error: seul");
  CHECK(decrire(u"throw { name: 'Seul' }") == u"Seul");
  CHECK(decrire(u"throw { name: '', message: 'm' }") == u"m");
  CHECK(decrire(u"throw { name: 7, message: 'm' }") == u"Error: m");
  CHECK(decrire(u"throw { get name(){ return 'N' }, message: 'm' }") == u"Error: m");
  CHECK(decrire(u"throw { name: 'X', message: 3 }") == u"X: (message illisible : pas une chaîne)");
  CHECK(decrire(u"throw { name: 'X', get message(){ return 'p' } }") ==
        u"X: (message illisible : accesseur non appelé)");
  CHECK(decrire(u"var p = { name: 'Herite', message: 'h' }; function E(){} E.prototype = p; throw new E()") ==
        u"Herite: h");
  CHECK(decrire(u"throw 'brut'") == u"brut");
  CHECK(decrire(u"throw 1.5") == u"1.5");
  CHECK(decrire(u"throw null") == u"null");
  CHECK(decrire(u"throw undefined") == u"undefined");
  CHECK(decrire(u"throw false") == u"false");
}

// DÉCISION DU CONTRÔLEUR (règle 4, la réserve de la tâche 8) : un accesseur
// qui récurse jusqu'à ce que push_frame rende Profondeur lève une RangeError,
// rattrapée DANS LA TRAME même qui n'a pas pu pousser ; la récursion remonte
// ensuite par des retours ordinaires, et une instruction à étapes (`a + b`,
// deux valueOf) tourne juste après. Node 20 : fond,5,true.
TEST(web_js_vm_an_accessor_that_exhausts_the_stack_is_caught_in_its_own_frame) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ return 2 } }, b = { valueOf: function(){ return 3 } };"
                  u" var prof = 0; var o = { get x(){ prof++; try { return this.x } catch (e) { return 'fond' } } };"
                  u" var r = o.x; r + ',' + (a + b) + ',' + (prof > 1000)"), std::string("fond,5,true"));
  CHECK_EQ(ev(vm, u"a + b"), std::string("5"));
}

// RÈGLE 3 : la trame qui rattrape ABANDONNE son instruction en cours -- son
// étape revient à 0. Ici `f` attend le getter (GetProp à l'étape 1) quand il
// lève ; la copie exceptionnelle du finally commence par `GetName a`, qui, à
// une étape restée à 1, prendrait `recu` pour la valeur d'un accesseur.
// Node 20 : 5.
TEST(web_js_vm_the_catching_frame_abandons_its_pending_instruction) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = { valueOf: function(){ return 2 } }, b = { valueOf: function(){ return 3 } };"
                  u" var o = { get x(){ throw 'g' } }; var r;"
                  u" function f(){ try { o.x } finally { r = a + b } } try { f() } catch (e) {} r"),
           std::string("5"));
  // La base qu'un appel par `with` pose sur la pile avant son getter
  // disparaît avec la restauration de sp (node 20 : 7, puis 3).
  CHECK_EQ(ev(vm, u"var o2 = { get f(){ throw [7] } }; var r2; with (o2) { try { f() } catch (e) { r2 = e[0] } } r2"),
           std::string("7"));
  CHECK_EQ(ev(vm, u"var s = 0; for (var i = 0; i < 3; i++) with (o2) { try { f() } catch (e) { s++ } } s"),
           std::string("3"));
}

// Un `return` qui sort d'un try SANS finally n'émet aucun TryEnd : la trame
// rendue emporte ses gestionnaires (Frame::base_gestionnaires). Sans cela,
// celui de `f` resterait le plus récent, et l'erreur de `g` y sauterait --
// dans une trame morte. Node 20 : bon.
TEST(web_js_vm_a_returning_frame_takes_its_handlers_with_it) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ try { return 1 } catch(e) { return 'faux' } } function g(){ f(); null.x }"
                  u" var r = 'debut'; try { g() } catch(e) { r = 'bon' } r"), std::string("bon"));
  CHECK_EQ(ev(vm, u"function f2(){ try { return 1 } catch(e) {} } f2(); null.x"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"function f3(){ try { return eval('try { 1 } catch(e) {}') } catch(e) {} } f3(); null.x"),
           std::string("THROW"));
  CHECK_EQ(ev(vm, u"1 + 1"), std::string("2"));
}

// Les sorties à travers des finally imbriqués, dans l'ordre de la pile des
// contrôles ; le catch et son maillon ; une exception qui traverse un `with`
// et un bloc `let` rend leurs maillons. Valeurs de node 20.
TEST(web_js_vm_finally_runs_in_order_on_break_continue_return_and_throw) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var l = ''; a: for (var i = 0; i < 3; i++) { try { try { if (i == 1) break a; l += i }"
                  u" finally { l += 'f' } } finally { l += 'F' } } l"), std::string("0fFfF"));
  CHECK_EQ(ev(vm, u"var l = ''; for (var i = 0; i < 3; i++) { try { if (i == 1) continue; l += i } finally { l += 'f' } } l"),
           std::string("0ff2f"));
  CHECK_EQ(ev(vm, u"var l = ''; try { try { throw 'x' } catch (e) { l += 'c' + e; throw 'y' } finally { l += 'f' } }"
                  u" catch (e2) { l += e2 } l"), std::string("cxfy"));
  CHECK_EQ(ev(vm, u"function h(){ try { try { return 'a' } finally { throw 'b' } } catch (e) { return e } } h()"),
           std::string("b"));
  CHECK_EQ(ev(vm, u"function k(){ for (var p in {a:1}) { try { return p } finally { continue } } return 'fin' } k()"),
           std::string("fin"));
  CHECK_EQ(ev(vm, u"var e = 'dehors'; try { throw 'dedans' } catch (e) { e } e"), std::string("dehors"));
  CHECK_EQ(ev(vm, u"var x = 'g'; var r; try { with ({x:'w'}) { throw 1 } } catch(e) { r = x } r"), std::string("g"));
  CHECK_EQ(ev(vm, u"try { let y = 1; throw 2 } catch(e) {} typeof y"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"function t(x){ try { if (x) throw 0 } catch(e){} finally { var q = function(){ return 'ok' + x };"
                  u" function hh(){ return 'h' } } return q() + hh() } t(0) + t(1)"), std::string("ok0hok1h"));
}

// Un arrêt qui tombe pendant qu'une exception est rattrapée ou qu'un valueOf
// qui lève est en vol : les gestionnaires sont un état de la machine, repris
// tel quel. Ni exception perdue, ni rattrapée deux fois (node 20 : 300,45150).
TEST(web_js_vm_handlers_survive_interruptions) {
  const std::u16string src =
      u"var n = 0; var a = { valueOf: function(){ n++; throw n } }; var s = 0;"
      u" for (var i = 0; i < 300; i++) { try { a + 1 } catch (e) { s += e } finally { s += 0 } } n + ',' + s";
  Heap h;
  Vm vm(h);
  int k = 0;
  auto source = [&] { return (++k % 3) == 0; };
  Interrupt in(source);
  Completion c = vm.eval(src, in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted) {
    ++reprises;
    Interrupt suite(source);
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK(reprises > 0);
  std::string s;
  if (c.value.is_string())
    for (char16_t u : c.value.as_str()->view()) s += char(u);
  CHECK_EQ(s, std::string("300,45150"));
}

// TryEnd FERME le gestionnaire : une erreur levée APRÈS un try fini, dans la
// même trame, ne saute pas dans son catch (node 20 : debut,bon, puis THROW).
TEST(web_js_vm_a_closed_try_no_longer_catches) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = 'debut'; function f(){ try { 1 } catch (e) { r = 'faux'; return } null.x }"
                  u" try { f() } catch (e) { r = r + ',bon' } r"), std::string("debut,bon"));
  CHECK_EQ(ev(vm, u"try {} catch (e) {} null.x"), std::string("THROW"));
}

// RÈGLE 3 : sp revient à son niveau du TryBegin. Une exception levée au
// milieu d'un appel laisse sinon ses opérandes sur la pile, à chaque tour :
// l'appelé, son `this`, huit arguments et la valeur qui lève -- 8 000 tours ×
// 11 cases dépassent kMaxStack (65 536). De même 7 000 tours quand le dernier
// argument est un appel par `with` : la base que GetNameCall pose avant son
// getter tient la onzième case. (⚠️ Un littéral de tableau ne fuit que deux
// cases par tour -- InitElem consomme ses éléments : sa première forme, sous
// le plafond, restait VERTE sans la restauration de sp.) Node 20 : 8000, 7000.
TEST(web_js_vm_a_caught_exception_leaves_the_operand_stack_where_its_try_found_it) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function q(){} var n = 0;"
                  u" for (var i = 0; i < 8000; i++) { try { q(1, 2, 3, 4, 5, 6, 7, 8, null.x) } catch (e) { n++ } } n"),
           std::string("8000"));
  CHECK_EQ(ev(vm, u"var o = { get f(){ throw 1 } }; var n = 0;"
                  u" for (var i = 0; i < 7000; i++) with (o) { try { q(1, 2, 3, 4, 5, 6, 7, 8, f()) }"
                  u" catch (e) { n++ } } n"), std::string("7000"));
}
