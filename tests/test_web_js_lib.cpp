// LA BIBLIOTHÈQUE (phase B du J3) -- les cellules Box, les natifs, Object,
// Function. Les familles volumineuses ont leur fichier (string, array, json,
// date). N'inclut que harness.hpp et js_eval.hpp.
#include <string>
#ifndef NDEBUG
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif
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

// --- tâche 11c : Object et Object.prototype -----------------------------------

TEST(web_js_object_reads_structure) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.keys({b: 1, a: 2}).length"), std::string("2"));
  CHECK_EQ(ev(vm, u"var k = Object.keys({b: 1, 2: 0, a: 2, 1: 0}); k[0] + k[1] + k[2] + k[3]"), std::string("12ba"));
  CHECK_EQ(ev(vm, u"var a = []; a[5] = 1; a[2] = 1; a.x = 1; var n = Object.getOwnPropertyNames(a);"
                  u" n[0] + n[1] + n[2] + n[3]"), std::string("25lengthx"));
  CHECK_EQ(ev(vm, u"var s = ''; var o = {z: 1}; o[3] = 1; o[0] = 1; for (var p in o) s += p; s"), std::string("03z"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]) === Object.getPrototypeOf(Object.getPrototypeOf([])) ? 'x' : 'ok'"), std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf(1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"typeof Object(1) + typeof Object(null) + typeof new Object('a')"), std::string("objectobjectobject"));
  CHECK_EQ(ev(vm, u"var o = {}; Object(o) === o"), std::string("true"));
  CHECK_EQ(ev(vm, u"({a: 1}).hasOwnProperty('a') + ',' + ({}).hasOwnProperty('toString') + ',' + 'ab'.hasOwnProperty('1')"),
           std::string("true,false,true"));
  CHECK_EQ(ev(vm, u"Object.prototype.isPrototypeOf({}) + ',' + ({}).propertyIsEnumerable('toString')"), std::string("true,false"));
  CHECK_EQ(ev(vm, u"typeof Object.setPrototypeOf"), std::string("undefined"));   // R7
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b) : prototype non inscriptible.
  CHECK_EQ(ev(vm, u"var p = Object.prototype; Object.prototype = 1; '' + (Object.prototype === p) + (p.constructor === Object)"),
           std::string("truetrue"));
  // Une Box String : ses indices virtuels, puis `length` (getOwnPropertyNames), et
  // seuls les indices dans keys ; valueOf rend le receveur, enveloppé s'il le faut.
  CHECK_EQ(ev(vm, u"var g = Object.getOwnPropertyNames(new Object('ab')); g[0] + g[1] + g[2] + ','"
                  u" + Object.keys(new Object('ab')).length"), std::string("01length,2"));
  CHECK_EQ(ev(vm, u"var q = {}; '' + (q.valueOf() === q) + typeof Object.prototype.valueOf.length"), std::string("truenumber"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf(function(){}) === Object.getPrototypeOf(Object)"), std::string("true"));
}

TEST(web_js_object_has_own_property_converts_its_argument_before_this) {
  Heap h;
  Vm vm(h);
  // ES5.1 §15.2.4.5 : ToString(V) PUIS ToObject(this). L'argument converti EN
  // PLACE, à son étape (le cas qui exerce [5k, 5k+4] sur un argument de natif).
  CHECK_EQ(ev(vm, u"var log = ''; var o = { ab: 1 };"
                  u" var r = o.hasOwnProperty({ toString: function(){ log += 't'; return 'ab' } }); r + log"),
           std::string("truet"));
}

// LA CONVERSION D'UN ARGUMENT OBJET PAR LE RÉPARTITEUR (étapes 5k..5k+4), une
// fois, et une seule -- à plat, sous torture, et sous arrêts répétés (chaque
// consultation de la source arrête ; resume() reprend à l'instruction exacte).
TEST(web_js_object_an_object_argument_is_converted_once_by_the_dispatcher) {
  const std::u16string src =
      u"var calls = 0, ok = 0; for (var i = 0; i < 200; i++)"
      u" if (({ab: 1}).hasOwnProperty({ toString: function(){ calls++; return 'ab' } })) ok++;"
      u" '' + ok + ',' + calls";
  {
    Heap h;
    Vm vm(h);
    CHECK_EQ(ev(vm, src), std::string("200,200"));
  }
  {
    Heap h;
    h.set_gc_stress_for_tests(true);
    Vm vm(h);
    CHECK_EQ(ev(vm, src), std::string("200,200"));
    CHECK(h.collections_for_tests() > 100);
  }
  {
    Heap h;
    Vm vm(h);
    Interrupt in([] { return true; });
    Completion c = vm.eval(src, in);
    int reprises = 0;
    while (c.kind == Completion::Kind::Interrupted && reprises < 100000) {
      ++reprises;
      Interrupt suite([] { return true; });
      c = vm.resume(suite);
    }
    REQUIRE(c.kind == Completion::Kind::Normal);
    CHECK_EQ(jstest::texte(c.value), std::string("200,200"));
    CHECK(reprises > 20);
  }
}

TEST(web_js_object_a_native_setter_does_not_convert_the_assigned_value) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var o = {}; var hop = o.hasOwnProperty; 0") == "0");
  // Un mutateur NATIF posé en C++ (defineProperty arrive en 12b) : l'appel
  // interne recopie ses arguments, il ne convertit pas la case de SetProp.
  Obj* o = nullptr;
  {
    Interrupt in;
    const Completion c = vm.eval(u"o", in);
    REQUIRE(c.kind == Completion::Kind::Normal);
    o = c.value.as_obj();
  }
  Interrupt in;
  const Completion hop = vm.eval(u"hop", in);
  REQUIRE(o->add_accessor(h, h.intern(u"x"), Value(), hop.value, kConfigurable));
  CHECK_EQ(ev(vm, u"(o.x = 5) + 1"), std::string("6"));     // pas « 51 »
}

TEST(web_js_object_freeze_seal_and_prevent_extensions) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = Object.freeze({a: 1}); o.a = 2; o.b = 3; delete o.a;"
                  u" '' + o.a + o.b + Object.isFrozen(o) + Object.isSealed(o) + Object.isExtensible(o)"),
           std::string("1undefinedtruetruefalse"));
  CHECK_EQ(ev(vm, u"var s = Object.seal({a: 1}); s.a = 2; delete s.a; '' + s.a + Object.isFrozen(s)"), std::string("2false"));
  CHECK_EQ(ev(vm, u"var a = [1, 2]; Object.freeze(a); a[0] = 9; a[5] = 1; a.length = 0;"
                  u" '' + a[0] + a.length + (5 in a) + Object.isFrozen(a)"), std::string("12falsetrue"));
  CHECK_EQ(ev(vm, u"Object.isFrozen([])"), std::string("false"));
  // ⚠️ ÉCART AU BRIEF (qui attendait true, comme V8) : ES5.1 §15.2.3.12 étape 2.b
  // -- `length` d'un tableau vide non extensible est une donnée INSCRIPTIBLE, donc
  // il n'est pas gelé. Scellé, oui : `length` est non configurable.
  CHECK_EQ(ev(vm, u"'' + Object.isFrozen(Object.preventExtensions([])) + Object.isSealed(Object.preventExtensions([]))"),
           std::string("falsetrue"));
  CHECK_EQ(ev(vm, u"Object.isFrozen(Object.freeze([]))"), std::string("true"));
  CHECK_EQ(ev(vm, u"function f(a){ Object.freeze(arguments); a = 9; return arguments[0] } f(1)"), std::string("1"));
  CHECK_EQ(ev(vm, u"Object.freeze(1)"), std::string("THROW"));
}

// LES REPORTS DE LA PHASE A (registre, « Carry to B »).
TEST(web_js_object_a_non_extensible_array_still_deletes_and_never_appends) {
  Heap h;
  Vm vm(h);
  // remove_index sous preventExtensions : l'assert(ok) d'object.cpp:191 (Debug).
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; Object.preventExtensions(a); delete a[0];"
                  u" '' + a.length + (0 in a) + a[1] + a[2]"), std::string("3false23"));
  // Le chemin rapide d'ajout (vm.cpp:1446) n'ajoute pas à un tableau non extensible…
  CHECK_EQ(ev(vm, u"a[a.length] = 9; a.length"), std::string("3"));
  // … et une propriété creuse == size y reste ÉCRIVABLE par le chemin ordinaire.
  CHECK_EQ(ev(vm, u"var b = [1, 2, 3]; delete b[1]; Object.preventExtensions(b); b[1] = 5; b[2] = 7;"
                  u" '' + (1 in b) + b[2]"), std::string("false7"));
}

// `length` NON INSCRIPTIBLE SUR UN TABLEAU ENCORE EXTENSIBLE (defineProperty, 12b ;
// posé ici en C++) : ni le chemin rapide d'ajout ni ecrire() n'écrivent un indice
// >= length (ES5.1 §15.4.5.1 étape 4.b), et `a.length = n` est ignoré. Un tableau
// gelé ne le distingue pas : il est aussi non extensible.
TEST(web_js_object_a_readonly_length_refuses_indices_beyond_it) {
  Heap h;
  Vm vm(h);
  Interrupt in;
  const Completion c = vm.eval(u"var a = [1, 2]; a", in);
  REQUIRE(c.kind == Completion::Kind::Normal);
  REQUIRE(c.value.as_obj()->cell_kind() == CellKind::Arr);
  static_cast<Arr*>(c.value.as_obj())->make_length_readonly();
  CHECK_EQ(ev(vm, u"a[2] = 9; a[5] = 1; a.length = 0; a[0] = 7;"
                  u" '' + a.length + (2 in a) + (5 in a) + a[0] + Object.isExtensible(a)"),
           std::string("2falsefalse7true"));
}

// R6, LE DISCRIMINANT DE L'ÉPOQUE : le mur balayé sur un gel. Chaque position
// du mur doit rendre le bon résultat (ou, au vrai plafond, ABORT) -- et, en
// Debug, l'assert d'époque de dispatch() garantit qu'aucun Retry ne suit une
// écriture sur le tableau (retirer la réserve de despecialiser DOIT le faire tomber).
TEST(web_js_object_a_freeze_refused_by_the_heap_replays_without_effect) {
  constexpr size_t kMarge = 2048, kBalayage = 8192, kPas = 64;
  size_t rejeux = 0;
  int faux = 0;
  for (size_t delta = 0; delta < kBalayage; delta += kPas) {
    Heap h;
    Vm vm(h);
    REQUIRE(ev(vm, u"var a = []; for (var i = 0; i < 64; i++) a[i] = i; 0") == "0");
    const size_t mur = h.live_bytes_for_tests() + kMarge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, u"Object.freeze(a); a[3] = 0; '' + Object.isFrozen(a) + a[63] + a[3] + a.length");
    if (r != "true63364" && r != "ABORT") { if (faux++ == 0) std::printf("    [gel] delta=%zu : %s\n", delta, r.c_str()); }
    rejeux += vm.retries_for_tests();
  }
  CHECK_EQ(faux, 0);
  CHECK(rejeux > 0);
}

#ifndef NDEBUG
// L'ASSERT D'ÉPOQUE DE dispatch() TOMBE (la règle : chaque garde a un cas qui
// échoue sans elle). Le crochet change en Retry le succès du prochain natif qui
// ÉCRIT ; un assert tue le processus -- d'où l'enfant, récolté ici. Le témoin
// (isExtensible, qui n'écrit pas) passe sans rejeu forcé.
TEST(web_js_lib_the_epoch_assert_fires_on_a_retry_after_a_native_write) {
  int tube[2];
  REQUIRE(pipe(tube) == 0);
  const pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    close(tube[0]);
    dup2(tube[1], 2);
    Heap h;
    Vm vm(h);
    if (ev(vm, u"var o = {}; 0") != "0") _exit(3);
    vm.force_retry_after_a_native_write_for_tests();
    if (ev(vm, u"Object.isExtensible(o)") != "true") _exit(4);
    (void)ev(vm, u"Object.preventExtensions(o)");
    _exit(0);
  }
  close(tube[1]);
  std::string sortie;
  char buf[512];
  for (ssize_t n; (n = read(tube[0], buf, sizeof buf)) > 0;) sortie.append(buf, static_cast<size_t>(n));
  close(tube[0]);
  int st = 0;
  REQUIRE(waitpid(pid, &st, 0) == pid);
  CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT);
  CHECK(sortie.find("Retry après une écriture sur un objet préexistant") != std::string::npos);
}
#endif
