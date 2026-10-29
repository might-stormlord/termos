// LA BIBLIOTHÈQUE (phase B du J3) -- les cellules Box, les natifs, Object,
// Function. Les familles volumineuses ont leur fichier (string, array, json,
// date). N'inclut que harness.hpp et js_eval.hpp.
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

// ⚠️ LES CAS QUI LISENT `String.prototype` / `Number.prototype` NE SONT PAS ICI :
// ces EXPRESSIONS exigent les globals `String` (11e) et `Number` (11f), et un
// script n'a aucun autre chemin vers ces prototypes (ni `Object.getPrototypeOf`,
// 11c). Ils vivent dans 11e (test_web_js_string.cpp) et 11f
// (test_web_js_number.cpp) -- sites 2, 3, 4, 5 et 7 ci-dessus.
TEST(web_js_lib_a_primitive_is_read_without_a_wrapper) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var b = true; b.k"), std::string("undefined"));
  // L'ACCÈS SANS ENVELOPPE (§6.2) : mille lectures n'allouent pas mille Box.
  const size_t avant = h.cells_for_tests();
  CHECK_EQ(ev(vm, u"var n = 0; for (var i = 0; i < 1000; i++) n += 'xy'.length; n"), std::string("2000"));
  CHECK(h.cells_for_tests() < avant + 100);
}

TEST(web_js_lib_with_on_a_primitive_wraps_it) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r; with ('abc') { r = length } r"), std::string("3"));
  CHECK_EQ(ev(vm, u"with (null) {}"), std::string("THROW"));
}

TEST(web_js_lib_every_function_has_a_fixed_length) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"(function(a, b, c){}).length"), std::string("3"));
  CHECK_EQ(ev(vm, u"function f(a){} f.length = 9; var d = delete f.length; '' + f.length + d"),
           std::string("1false"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in f) k += p; k"), std::string(""));   // ni length ni prototype
  CHECK_EQ(ev(vm, u"eval.length"), std::string("1"));
  CHECK_EQ(ev(vm, u"((a, b) => 0).length"), std::string("2"));
}

// §12.9 : UN CAS PAR LIGNE du tableau des attributs porteurs (lastIndex : satellite).
TEST(web_js_lib_the_load_bearing_attributes_of_section_12_9) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function g(){} var p = g.prototype; g.prototype = 1;"
                  u" '' + (delete g.prototype) + (g.prototype === 1)"), std::string("falsetrue"));   // inscriptible, non configurable
  CHECK_EQ(ev(vm, u"function k(){} var s = ''; for (var x in k) s += x; s"), std::string(""));         // non énumérable
  CHECK_EQ(ev(vm, u"'' + (delete [].length)"), std::string("false"));
}

TEST(web_js_lib_array_prototype_is_an_array_and_errors_are_error_boxes) {
  Heap h;
  Vm vm(h);
  REQUIRE(vm.intrinsics().array_proto->cell_kind() == CellKind::Arr);
  Interrupt in;
  const Completion c = vm.eval(u"null.x", in);
  REQUIRE(c.kind == Completion::Kind::Throw);
  REQUIRE(c.value.as_obj()->cell_kind() == CellKind::Box);
  CHECK(static_cast<Box*>(c.value.as_obj())->box_class() == BoxClass::Error);
  CHECK(vm.describe_exception(c.value).find(u"TypeError") == 0);
}

// La Box est ici atteinte par `with` (le seul chemin sans le global `String`) ;
// le pendant par une méthode posée sur String.prototype vit en 11e
// (web_js_string_a_string_box_survives_the_gc_torture).
TEST(web_js_lib_boxes_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = 0; for (var i = 0; i < 40; i++) { with ('a' + i) { s += length } }"
                  u" var r; with ('xyz') { r = length } s + r"), std::string("113"));
  CHECK(h.collections_for_tests() > 100);
}

// --- tâche 11b : le répartiteur des natifs ------------------------------------

TEST(web_js_lib_function_prototype_is_a_callable_native) {
  Heap h;
  Vm vm(h);
  REQUIRE(vm.intrinsics().function_proto->cell_kind() == CellKind::Fun);
  // typeof d'un Fun natif : "function" PAR TEST DE TYPE (§6.2).
  Obj* g = vm.global();
  Str* nom = h.intern(u"fp2");
  REQUIRE(g->add_own(h, nom, Value::function(static_cast<Fun*>(vm.intrinsics().function_proto)), kDefaultData));
  CHECK_EQ(ev(vm, u"typeof fp2 + fp2() + fp2.length"), std::string("functionundefined0"));   // ES5.1 §15.3.4
  CHECK_EQ(ev(vm, u"new fp2()"), std::string("THROW"));   // pas un constructeur
}

TEST(web_js_lib_object_prototype_to_string_names_the_class) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"({}).toString()"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"var t = ({}).toString; var a = [1]; a.t = t; a.t()"), std::string("[object Array]"));
  CHECK_EQ(ev(vm, u"var f = function(){}; f.t = t; f.t()"), std::string("[object Function]"));
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { e.t = t; r = e.t() } r"), std::string("[object Error]"));
  CHECK_EQ(ev(vm, u"(function(){ arguments.t = t; return arguments.t() })()"), std::string("[object Arguments]"));
  // (Une PRIMITIVE comme receveur -- « [object String] », « [object Number] », SANS
  // Box -- exige `String.prototype`/`Number.prototype` : cas en 11e et 11f.)
  CHECK_EQ(ev(vm, u"t.length + ',' + (t.prototype === undefined) + ',' + typeof t"), std::string("0,true,function"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in {}) k += p; k"), std::string(""));   // non énumérable
  CHECK_EQ(ev(vm, u"new t()"), std::string("THROW"));
}

TEST(web_js_lib_to_primitive_calls_a_native_to_string_without_a_frame) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'' + {}"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"({}) + 1"), std::string("[object Object]1"));
  CHECK_EQ(ev(vm, u"var o = {}; o[{}] = 3; o['[object Object]']"), std::string("3"));   // la clé calculée
  CHECK_EQ(ev(vm, u"({}) == '[object Object]'"), std::string("true"));
}

// LE RÉPARTITEUR CONVERTIT EN PLACE ET REPREND (§9.2, §9.4) : sous torture, et
// avec un arrêt à CHAQUE consultation, la conversion d'un opérande de natif
// n'est ni perdue ni rejouée. (Object.prototype.toString n'a pas d'argument
// converti : le cas qui exerce les étapes 5k..5k+4 sur un argument vit en 11c,
// sur hasOwnProperty ; celui-ci tient la pile et l'issue Returned.)
TEST(web_js_lib_a_native_called_internally_under_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var s = ''; for (var i = 0; i < 30; i++) s += {} + i; s.length", in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted && reprises < 100000) {
    ++reprises;
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(c.value.as_number(), 30.0 * 15 + 10 + 20 * 2);   // « [object Object] » = 15 unités, i : 10×1 + 20×2
  CHECK(reprises > 0);
}

// LES MÊMES CHEMINS SOUS TORTURE (§10.3) : une collecte à chaque frontière
// d'instruction ne perd ni le natif, ni son receveur, ni la chaîne qu'il rend.
TEST(web_js_lib_natives_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var t = ({}).toString; var a = [1]; a.t = t; a.t() + ({}).toString()"),
           std::string("[object Array][object Object]"));
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { e.t = t; r = e.t() } r"), std::string("[object Error]"));
  CHECK_EQ(ev(vm, u"var o = {}; o[{}] = 3; o['[object Object]'] + ('' + {}) + (({}) == '[object Object]')"),
           std::string("3[object Object]true"));
  CHECK_EQ(ev(vm, u"new t()"), std::string("THROW"));
  CHECK(h.collections_for_tests() > 10);
}

#ifndef NDEBUG
// L'ÉPOQUE (R6) : une écriture sur un objet PRÉEXISTANT la fait bouger, une
// écriture sur un objet né dans l'instruction non.
TEST(web_js_lib_the_debug_write_epoch_counts_only_preexisting_objects) {
  Heap h;
  PlainObj* vieux = h.new_object(nullptr);
  Heap::mark_instruction_start();
  const uint64_t e0 = Heap::write_epoch();
  PlainObj* neuf = h.new_object(nullptr);
  REQUIRE(neuf->add_own(h, h.intern(u"a"), Value::number(1), kDefaultData));
  CHECK_EQ(Heap::write_epoch(), e0);
  REQUIRE(vieux->add_own(h, h.intern(u"b"), Value::number(1), kDefaultData));
  CHECK_EQ(Heap::write_epoch(), e0 + 1);
  vieux->prevent_extensions();
  CHECK_EQ(Heap::write_epoch(), e0 + 2);
}
#endif
