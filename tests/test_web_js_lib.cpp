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
