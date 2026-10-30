// LA BIBLIOTHÈQUE (phase B du J3) -- les cellules Box, les natifs, Object,
// Function. Les familles volumineuses ont leur fichier (string, array, json,
// date). N'inclut que harness.hpp et js_eval.hpp.
#include <cstdio>
#include <set>
#include <sstream>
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
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var s = 0; for (var i = 0; i < 40; i++) { with ('a' + i) { s += length } }"
                  u" var r; with ('xyz') { r = length } s + r"), std::string("113"));
  // 12b : un accesseur posé par defineProperty et Object.create, en boucle -- le
  // descripteur lu en JS, l'objet neuf, ni perdus ni rejoués.
  CHECK_EQ(ev(vm, u"var t = 0; for (var j = 0; j < 20; j++) { var o = Object.create({ b: j }, { v: { value: j, enumerable: true } });"
                  u" Object.defineProperty(o, 'g', { get: function(){ return this.v + this.b }, configurable: true }); t += o.g }"
                  u" t + ',' + Object.getOwnPropertyDescriptor(o, 'g').configurable"), std::string("380,true"));
  CHECK(h.collections_for_tests() - apres_amorce > 100);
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
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var t = ({}).toString; var a = [1]; a.t = t; a.t() + ({}).toString()"),
           std::string("[object Array][object Object]"));
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { e.t = t; r = e.t() } r"), std::string("[object Error]"));
  CHECK_EQ(ev(vm, u"var o = {}; o[{}] = 3; o['[object Object]'] + ('' + {}) + (({}) == '[object Object]')"),
           std::string("3[object Object]true"));
  CHECK_EQ(ev(vm, u"new t()"), std::string("THROW"));
  CHECK(h.collections_for_tests() - apres_amorce > 10);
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
    // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
    // 10 tours et non 200 (revue de 13) : sous la torture, en Debug ASan, 200 tours
    // coûtaient ~18 s (~40 collectes par tour) ; chaque tour exerce la même fenêtre
    // de conversion sous collecte, et une double conversion donnerait calls = 2 × ok.
    const std::u16string dix =
        u"var calls = 0, ok = 0; for (var i = 0; i < 10; i++)"
        u" if (({ab: 1}).hasOwnProperty({ toString: function(){ calls++; return 'ab' } })) ok++;"
        u" '' + ok + ',' + calls";
    const size_t apres_amorce = h.collections_for_tests();
    CHECK_EQ(ev(vm, dix), std::string("10,10"));
    CHECK(h.collections_for_tests() - apres_amorce > 100);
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

// --- tâche 11d : Function -- call, apply, bind, new Function, et le tremplin ---

TEST(web_js_function_call_and_apply_rebind_this) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return this.x + a + b } f.call({x: 1}, 2, 3)"), std::string("6"));
  CHECK_EQ(ev(vm, u"var x = 10; function g(){ return this.x } g.call(null)"), std::string("10"));   // script : nul -> global
  CHECK_EQ(ev(vm, u"Object.prototype.toString.call(null) + Object.prototype.toString.call()"),
           std::string("[object Null][object Undefined]"));                                        // natif : this BRUT
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, [2, 3])"), std::string("6"));
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, {length: 2, 0: 2, 1: 3})"), std::string("6"));
  CHECK_EQ(ev(vm, u"function h(){ return f.apply({x: 0}, arguments) } h(1, 2)"), std::string("3"));
  CHECK_EQ(ev(vm, u"f.apply(null, 1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Function.prototype.call.call(f, {x: 4}, 5, 6)"), std::string("15"));
  CHECK_EQ(ev(vm, u"Function.prototype.apply.call(f, {x: 4}, [5, 6])"), std::string("15"));
  CHECK_EQ(ev(vm, u"f.apply({x: 1}, {length: -1})"), std::string("THROW"));   // ToUint32 : 2^32-1
  // UN NATIF atteint par `apply` : le receveur est le 1er argument, PAS la cible d'apply.
  CHECK_EQ(ev(vm, u"Object.prototype.toString.apply([])"), std::string("[object Array]"));
  // … et avec un tableau d'arguments (le receveur n'est plus lu dans une case de
  // l'instruction : le cas précédent, sans tableau, reste EN PLACE).
  CHECK_EQ(ev(vm, u"Object.prototype.toString.apply([], [])"), std::string("[object Array]"));
  CHECK_EQ(ev(vm, u"'' + ({}).hasOwnProperty.apply({ab: 1}, ['ab'])"), std::string("true"));
  // UN `apply` DÉPLIÉ PAR UN AUTRE : le receveur (1er élément du premier tableau,
  // déjà AU-DESSUS de sp_) ne doit pas être écrasé par les éléments du second.
  CHECK_EQ(ev(vm, u"Function.prototype.apply.apply(function(a){ return this.n + a }, [{n: 'x'}, ['p']])"),
           std::string("xp"));
  // `call`/`apply` SANS argument : le receveur undefined n'est pas une case, et le
  // natif qui le convertit (ToObject) lève quand même -- hors place, sans JS.
  CHECK_EQ(ev(vm, u"Object.prototype.valueOf.call()"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.prototype.valueOf.apply()"), std::string("THROW"));
  // O6 : le répartiteur compte ses intrinsèques.
  CHECK(vm.intrinsic_counts_for_tests()[static_cast<size_t>(IntrinsicId::Call)] >= 4);
  CHECK(vm.intrinsic_counts_for_tests()[static_cast<size_t>(IntrinsicId::Apply)] >= 6);
}

TEST(web_js_function_bind_flattens_and_constructs) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return this.x + a + b } var b = f.bind({x: 1}, 2); '' + b(3) + b.length"), std::string("61"));
  CHECK_EQ(ev(vm, u"var bb = f.bind({x: 1}, 2).bind({x: 100}, 3); '' + bb() + bb.length"), std::string("60"));   // le this d'ORIGINE
  CHECK_EQ(ev(vm, u"var P = function(a, b){ this.s = a + b }; var B = P.bind(null, 1); var o = new B(2);"
                  u" '' + o.s + (o instanceof P) + (o instanceof B) + ('prototype' in B)"), std::string("3truetruefalse"));
  // AUCUNE RÉCURSION C++ : cent mille bind successifs (Debug + ASan compris).
  CHECK_EQ(ev(vm, u"var g = function(){ return 7 }; for (var i = 0; i < 100000; i++) g = g.bind(null); g()"), std::string("7"));
  CHECK_EQ(ev(vm, u"new (Function.prototype.call.bind(f))()"), std::string("THROW"));   // call n'a pas de [[Construct]]
  CHECK_EQ(ev(vm, u"new ((() => 1).bind(null))()"), std::string("THROW"));               // une fléchée non plus
}

TEST(web_js_function_constructor_compiles_in_the_global_scope) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"new Function('a', 'b', 'return a + b')(1, 2)"), std::string("3"));
  CHECK_EQ(ev(vm, u"Function('a,b', 'return b')(1, 2)"), std::string("2"));
  CHECK_EQ(ev(vm, u"Function('return this')() === this"), std::string("true"));
  CHECK_EQ(ev(vm, u"var z = 1; function m(){ var z = 2; return Function('return z')() } m()"), std::string("1"));
  CHECK_EQ(ev(vm, u"Function({ toString: function(){ return 'return 5' } })()"), std::string("5"));
  CHECK_EQ(ev_err(vm, u"Function('}')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev(vm, u"typeof Function.prototype + (Function.prototype.constructor === Function)"), std::string("functiontrue"));
  CHECK_EQ(ev(vm, u"Function()()"), std::string("undefined"));
}

TEST(web_js_function_to_string_says_native_code_only_for_natives) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.prototype.toString.toString()"), std::string("function toString() { [native code] }"));
  CHECK_EQ(ev(vm, u"Function.prototype.call.toString()"), std::string("function call() { [native code] }"));
  CHECK_EQ(ev(vm, u"(function f(a){ return a }).toString()"), std::string("function f() { [code source non conservé] }"));
  CHECK_EQ(ev(vm, u"Function.prototype.toString.call({})"), std::string("THROW"));   // Verif::Fonction
}

// LE TREMPLIN : un appel déplié (bind) vers un natif dont l'argument exige du JS.
TEST(web_js_function_the_trampoline_converts_outside_the_instruction) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var hop = Object.prototype.hasOwnProperty.bind({ab: 1});"
                  u" hop({ toString: function(){ log += 't'; return 'ab' } }) + log"), std::string("truet"));
  CHECK_EQ(ev(vm, u"Object.prototype.hasOwnProperty.apply({ab: 1}, [{ toString: function(){ return 'ab' } }])"), std::string("true"));
  // UN `new` DÉPLIÉ par le tremplin garde son [[Construct]] (`String`, le cas du
  // brief, arrive en 11e : `Function` est la seule cible constructible à conversion).
  CHECK_EQ(ev(vm, u"new (Function.bind(null, 'a'))({ toString: function(){ return 'return a + 1' } })(2)"), std::string("3"));
  // L'APPEL INTERNE (Recu) vers un natif qui exige du JS : le tremplin aussi.
  CHECK_EQ(ev(vm, u"({ toString: Function.prototype.call.bind(hop, {ab: 1}, { toString: function(){ return 'ab' } }) }) + ''"),
           std::string("true"));
}

TEST(web_js_function_a_self_containing_apply_chain_is_a_named_range_error) {
  Heap h;
  Vm vm(h);
  const std::string m = ev_err(vm, u"var A = Function.prototype.apply; var a = []; a[0] = A; a[1] = a; A.apply(A, a)");
  CHECK_EQ(m.rfind("RangeError", 0), 0u);
  CHECK(m.find("dépliage") != std::string::npos);
}

TEST(web_js_function_calls_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"function f(a, b){ return [this.x, a, b].length + a } var s = 0;"
                  u" for (var i = 0; i < 20; i++) s += f.call({x: [i]}, i, 0) + f.apply(null, [1, [2]]) + f.bind({}, 2)(3);"
                  u" s"), std::string("430"));
  CHECK(h.collections_for_tests() - apres_amorce > 100);
}

// LE MUR BALAYÉ SUR UN APPEL DÉPLIÉ : les arguments liés sont posés AU-DESSUS de
// sp_, jamais dans les cases de l'instruction -- un Retry (push_frame refusé par
// le tas) rejoue l'instruction sur des opérandes intacts.
TEST(web_js_function_a_bound_call_refused_by_the_heap_replays_on_intact_operands) {
  constexpr size_t kMarge = 512, kBalayage = 8192, kPas = 32;
  size_t rejeux = 0;
  int faux = 0;
  for (size_t delta = 0; delta < kBalayage; delta += kPas) {
    Heap h;
    Vm vm(h);
    REQUIRE(ev(vm, u"var g = (function(a, b){ return a + b }).bind(null, 'x');"
                   u" var hop = Object.prototype.hasOwnProperty.bind({ab: 1}); 0") == "0");
    const size_t mur = h.live_bytes_for_tests() + kMarge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, u"'' + g('y') + hop({ toString: function(){ return 'ab' } }) + g('z') + g('w')");
    if (r != "xytruexzxw" && r != "ABORT") { if (faux++ == 0) std::printf("    [bind] delta=%zu : %s\n", delta, r.c_str()); }
    rejeux += vm.retries_for_tests();
  }
  CHECK_EQ(faux, 0);
  CHECK(rejeux > 0);
}

// --- 12a : l'amorce, les intrinsèques %nom, le refus nommé, les erreurs en JavaScript ---

TEST(web_js_the_bootstrap_source_compiles) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = compile_bootstrap(h, in, err);
  if (c == nullptr) std::printf("    amorce, ligne %u : %s\n", err.line, jstest::en_utf8(err.message).c_str());
  REQUIRE(c != nullptr);
  Vm a(h, c), b(h, c);                                  // UNE amorce, DEUX Vm
  CHECK(!a.compiled_its_own_bootstrap_for_tests());
  CHECK_EQ(ev(a, u"Error.prototype.x = 1; typeof TypeError"), std::string("function"));
  CHECK_EQ(ev(b, u"typeof Error.prototype.x"), std::string("undefined"));   // ses objets à elle
  Heap h2;
  Vm v(h2);
  CHECK(v.compiled_its_own_bootstrap_for_tests());
}

// L'AMORCE NE LIT AUCUN NOM GLOBAL : chaque GetName/SetName/TypeofName/
// GetNameCall/DeleteName du Chunk désigne un nom DÉCLARÉ quelque part dans
// l'amorce (paramètre, var, fonction, let/const) ou `arguments`.
TEST(web_js_the_bootstrap_reads_no_global_name) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = compile_bootstrap(h, in, err);
  REQUIRE(c != nullptr);
  std::set<std::string> declares = {"arguments"};
  auto u8 = [](const Str* s) { return jstest::en_utf8(s->view()); };
  for (const FunctionTemplate& g : c->gabarits) {
    if (g.nom) declares.insert(u8(g.nom));
    for (Str* p : g.parametres) declares.insert(u8(p));
    for (Str* v : g.vars) declares.insert(u8(v));
  }
  const std::string d = disassemble_for_tests(*c);
  std::istringstream lignes(d);
  std::string l, fautifs;
  while (std::getline(lignes, l)) {
    std::istringstream mots(l);
    std::string op, nom;
    mots >> op >> nom;
    if (op == "DeclLexical") declares.insert(nom);
  }
  std::istringstream lignes2(d);
  while (std::getline(lignes2, l)) {
    std::istringstream mots(l);
    std::string op, nom;
    mots >> op >> nom;
    if ((op == "GetName" || op == "GetNameCall" || op == "SetName" || op == "TypeofName" || op == "DeleteName") &&
        !declares.count(nom))
      fautifs += nom + " ";
  }
  if (!fautifs.empty()) std::printf("    noms globaux lus par l'amorce : %s\n", fautifs.c_str());
  CHECK(fautifs.empty());
}

TEST(web_js_a_user_script_cannot_call_an_intrinsic) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"%ToString(1)").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"eval('%NewError(0)')").rfind("SyntaxError", 0), 0u);
  // Ronde 1 : le constructeur Function analyse aussi en mode ordinaire.
  CHECK_EQ(ev_err(vm, u"new Function('return %ToString(1)')").rfind("SyntaxError", 0), 0u);
}

TEST(web_js_errors_are_constructed_by_the_bootstrap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var e = new TypeError('m'); e.message + (e instanceof Error) + e.name + Object.prototype.toString.call(e)"),
           std::string("mtrueTypeError[object Error]"));
  CHECK_EQ(ev(vm, u"'' + new Error('a') + '|' + RangeError('b') + '|' + new Error()"), std::string("Error: a|RangeError: b|Error"));
  CHECK_EQ(ev(vm, u"new Error().hasOwnProperty('message') + ',' + (Error.prototype.message === '')"), std::string("false,true"));
  CHECK_EQ(ev(vm, u"new Error({ toString: function(){ return 'z' } }).message"), std::string("z"));
  // ⚠️ ATTENDU DU BRIEF CORRIGÉ : `true + 1` vaut 2 (node le rend) -- la virgule sépare les deux faits.
  CHECK_EQ(ev(vm, u"var r; try { null.x } catch (e) { r = (e instanceof TypeError) + ',' + e.constructor.length } r"),
           std::string("true,1"));
  CHECK_EQ(ev(vm, u"var r; try { encodeURIComponent('\\uD800') } catch (e) { r = e instanceof URIError } r"), std::string("true"));
  CHECK_EQ(ev(vm, u"Error.prototype.toString.call({ name: 'N', message: 'M' })"), std::string("N: M"));
  CHECK_EQ(ev(vm, u"new (Error.prototype.toString)()"), std::string("THROW"));   // une intégrée non constructeur
  CHECK_EQ(ev(vm, u"'prototype' in Error.prototype.toString"), std::string("false"));
  CHECK_EQ(ev(vm, u"Error.prototype.toString.call(1)"), std::string("THROW"));   // this BRUT : pas d'enveloppe
}

// LE PENDANT DE 11b POUR CallIntrinsic : `%ToString(objet)` (dans le constructeur
// d'Error de l'amorce) convertit son argument EN PLACE, reprenable -- sous torture,
// et avec un arrêt à CHAQUE consultation, ni perdu ni rejoué.
TEST(web_js_an_intrinsic_converts_its_argument_in_place_under_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var log = '', s = ''; for (var i = 0; i < 10; i++)"
                         u" s += new Error({ toString: function(){ log += 't'; return 'm' + i } }).message; s + log", in);
  int reprises = 0;
  while (c.kind == Completion::Kind::Interrupted && reprises < 100000) {
    ++reprises;
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("m0m1m2m3m4m5m6m7m8m9tttttttttt"));   // un `t` par appel : jamais rejoué
  CHECK(reprises > 0);
  CHECK(h.collections_for_tests() - apres_amorce > 100);
}

// R8 (§5.2, §12.2) : un message qui NOMME ce qui manque -- sans aucune souche.
TEST(web_js_a_post_es51_name_is_refused_by_name_without_a_stub) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"[].find(function(){})"), std::string("TypeError: `Array.prototype.find` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"'abc'.startsWith('a')"), std::string("TypeError: `String.prototype.startsWith` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"Object.assign({}, {})"), std::string("TypeError: `Object.assign` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev_err(vm, u"new Map()"), std::string("ReferenceError: `Map` n'existe pas au jalon 3 (ES2015)"));
  CHECK_EQ(ev(vm, u"typeof Map === 'undefined'"), std::string("true"));
  // `Array.prototype` comme EXPRESSION exige le global `Array` (12c, APRÈS cette tâche
  // dans l'entrelacement) : le prototype est atteint par un littéral.
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]).find ? 1 : 2"), std::string("2"));
  CHECK_EQ(ev(vm, u"'find' in Object.getPrototypeOf([])"), std::string("false"));
  CHECK_EQ(ev_err(vm, u"({}).foo()"), std::string("TypeError: `foo` n'est pas une fonction"));
  // Une ligne de porteur Global ne vaut que pour un nom NU (receveur undefined) : `o.Map()` n'est pas `Map`.
  CHECK_EQ(ev_err(vm, u"({}).Map()"), std::string("TypeError: `Map` n'est pas une fonction"));
  // Ronde 1 (M3) : « n'existe pas » seulement si l'appelé vaut undefined -- une valeur posée
  // par la page sous un nom connu est une TypeError ordinaire.
  CHECK_EQ(ev_err(vm, u"String.prototype.repeat = 7; 'a'.repeat(2)"), std::string("TypeError: `repeat` n'est pas une fonction"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf([]).find = function(){ return 1 }; [].find()"), std::string("1"));   // le polyfill s'installe
}

namespace {
// UNE AMORCE D'ESSAI, compilée en mode Bootstrap et instanciée par Vm(h, c) :
// elle expose chaque intrinsèque de 12a qu'aucune intégrée n'appelle encore
// (12b et la suite le feront) sous un global -- chacune reçoit ainsi son cas.
constexpr std::u16string_view kAmorceDEssai = uR"js((function () {
  %Install('Global', 'texte', function (x) { return %ToString(x) }, 1);
  %Install('Global', 'aNombre', function (x) { return %ToNumber(x) }, 1);
  %Install('Global', 'aObjet', function (x) { return %ToObject(x) }, 1);
  %Install('Global', 'aUint32', function (x) { return %ToUint32(x) }, 1);
  %Install('Global', 'aEntier', function (x) { return %ToInteger(x) }, 1);
  %Install('Global', 'coercible', function (x) { return %CheckCoercible(x) }, 1);
  %Install('Global', 'appelable', function (x) { return %IsCallable(x) }, 1);
  %Install('Global', 'leveRange', function (m) { %ThrowRangeError(m) }, 1);
  %Install('Global', 'appel', function (f, t, a) { return %Call(f, t, a) }, 3);
  %Install('Global', 'longueur', function (a, b, c) {}, 0);
  %InstallCtor('Erreur5', function (a, b) { return %NewError(5) }, 5, 1);
})();)js";
}  // namespace

TEST(web_js_each_bootstrap_intrinsic_does_what_its_row_says) {
  Heap h;
  Interrupt in;
  CompileError err;
  Chunk* c = Compiler::compile(h, kAmorceDEssai, CompileMode::Bootstrap, in, err);
  if (c == nullptr) std::printf("    amorce d'essai, ligne %u : %s\n", err.line, jstest::en_utf8(err.message).c_str());
  REQUIRE(c != nullptr);
  Vm vm(h, c);
  CHECK_EQ(ev(vm, u"texte() + texte(12) + texte({ toString: function(){ return 'o' } })"), std::string("undefined12o"));
  CHECK_EQ(ev(vm, u"'' + aNombre() + aNombre('12') + aNombre({ valueOf: function(){ return 3 } })"),
           std::string("NaN123"));
  CHECK_EQ(ev(vm, u"typeof aObjet(1) + (aObjet(1) instanceof Object)"), std::string("objecttrue"));
  CHECK_EQ(ev(vm, u"aObjet(null)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"'' + aUint32(-1) + ',' + aUint32()"), std::string("4294967295,0"));
  CHECK_EQ(ev(vm, u"'' + aEntier(-3.7) + ',' + aEntier('x') + ',' + aEntier(Infinity) + ',' + (1 / aEntier(-0.5))"),
           std::string("-3,0,Infinity,-Infinity"));
  CHECK_EQ(ev(vm, u"coercible(null)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"coercible(void 0)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"coercible(5)"), std::string("5"));
  CHECK_EQ(ev(vm, u"'' + appelable(function(){}) + appelable({}) + appelable(Object)"), std::string("truefalsetrue"));
  CHECK_EQ(jstest::ev_err(vm, u"leveRange('m')"), std::string("RangeError: m"));
  // %Call est un appel ORDINAIRE : il ne lit pas Function.prototype.call, qu'un script écrase.
  CHECK_EQ(ev(vm, u"Function.prototype.call = null; appel(function(a){ return this.k + a }, { k: 1 }, 2)"),
           std::string("3"));
  // %Install fixe la `length` (set_own_value) : trois paramètres, longueur 0.
  CHECK_EQ(ev(vm, u"'' + longueur.length + appel.length"), std::string("03"));
  // %InstallCtor aussi (deux paramètres, longueur 1), et le lien prototype <-> constructeur.
  CHECK_EQ(ev(vm, u"var e = new Erreur5(); '' + Erreur5.length + (e instanceof Erreur5) + (e.constructor === Erreur5)"),
           std::string("1truetrue"));
  // Non énumérable, configurable (ES5.1 §15, introduction). (`indexOf` des tableaux : 12c.)
  CHECK_EQ(ev(vm, u"var k = 'aucune'; for (var p in this) if (p === 'texte') k = p; k + ',' + delete longueur"),
           std::string("aucune,true"));
}

// UNE AMORCE FAUTIVE EST UN DÉFAUT DE CONSTRUCTION (§12.3) : une intrinsèque
// inconnue ou d'arité fausse ne compile pas, NOMMÉE ; une amorce qui lève, ou
// absente, laisse la Vm naufragée -- tout eval() avorte, jamais une rangée de page.
TEST(web_js_a_faulty_bootstrap_is_a_construction_defect) {
  Heap h;
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, u"%Nope(1)", CompileMode::Bootstrap, in, err) == nullptr);
  CHECK(jstest::en_utf8(err.message).find("intrinsèque inconnue %Nope") != std::string::npos);
  CHECK(Compiler::compile(h, u"%ToString(1, 2)", CompileMode::Bootstrap, in, err) == nullptr);
  CHECK(jstest::en_utf8(err.message).find("%ToString") != std::string::npos);
  Chunk* c = Compiler::compile(h, u"(function () { %ThrowTypeError('x') })()", CompileMode::Bootstrap, in, err);
  REQUIRE(c != nullptr);
  Vm leve(h, c);
  CHECK_EQ(ev(leve, u"1"), std::string("ABORT"));
  Vm absente(h, nullptr);
  CHECK_EQ(ev(absente, u"1"), std::string("ABORT"));
  // L'IMAGE (12c) : une image NON VALIDE (la source n'a pas compilé) ne se scelle
  // pas -- compile_bootstrap rend alors nullptr, et Vm(h) fait naufrage par la
  // même branche que `absente` ci-dessus.
  CHECK(seal_bootstrap(h, BootstrapImage{}) == nullptr);
}

namespace {
// DEUX CHUNK ÉGAUX CHAMP PAR CHAMP (revue de 12c, M2) : le désassemblage, chaque
// constante (valeur, et internée ou non -- §7.1), chaque champ de chaque gabarit
// (par TEXTE : deux tas), les lignes, les noms appelés, les motifs (leur source).
std::string ecart_de_chunks(const Chunk& a, const Chunk& b) {
  auto u8 = [](const Str* s) { return s == nullptr ? std::string("<nul>") : jstest::en_utf8(s->view()); };
  if (disassemble_for_tests(a) != disassemble_for_tests(b)) return "désassemblage";
  if (a.code != b.code) return "code";
  if (a.constantes.size() != b.constantes.size()) return "nombre de constantes";
  for (size_t i = 0; i < a.constantes.size(); ++i) {
    const Value &x = a.constantes[i], &y = b.constantes[i];
    if (x.js_type() != y.js_type()) return "type de constante " + std::to_string(i);
    if (x.is_number() && !same_value(x, y)) return "nombre " + std::to_string(i);
    if (x.is_string() && (u8(x.as_str()) != u8(y.as_str()) || x.as_str()->interned() != y.as_str()->interned()))
      return "chaîne " + std::to_string(i);
  }
  if (a.gabarits.size() != b.gabarits.size()) return "nombre de gabarits";
  for (size_t i = 0; i < a.gabarits.size(); ++i) {
    const FunctionTemplate &g = a.gabarits[i], &k = b.gabarits[i];
    if (g.entree != k.entree || u8(g.nom) != u8(k.nom) || g.fonctions != k.fonctions || g.flags != k.flags ||
        g.ligne != k.ligne || g.parametres.size() != k.parametres.size() || g.vars.size() != k.vars.size())
      return "gabarit " + std::to_string(i);
    for (size_t j = 0; j < g.parametres.size(); ++j)
      if (u8(g.parametres[j]) != u8(k.parametres[j])) return "paramètre du gabarit " + std::to_string(i);
    for (size_t j = 0; j < g.vars.size(); ++j)
      if (u8(g.vars[j]) != u8(k.vars[j])) return "var du gabarit " + std::to_string(i);
  }
  if (a.lignes != b.lignes) return "lignes";
  if (a.noms_appeles != b.noms_appeles) return "noms appelés";
  if (a.motifs.size() != b.motifs.size()) return "nombre de motifs";
  for (size_t i = 0; i < a.motifs.size(); ++i)
    if (a.motifs[i]->source != b.motifs[i]->source || a.motifs[i]->code.size() != b.motifs[i]->code.size() ||
        a.motifs[i]->captures != b.motifs[i]->captures || a.motifs[i]->drapeaux != b.motifs[i]->drapeaux)
      return "motif " + std::to_string(i);
  return "";
}
}  // namespace

// L'IMAGE D'AMORCE (12a étape 8, déclenchée en 12c par la règle 12a-8) : produite
// UNE fois par processus, scellée dans chaque tas. Le scellement est, champ par
// champ, la COMPILATION DIRECTE de la source (M2 de la revue : comparer deux
// scellements entre eux ne verrait pas un champ oublié par produire_image) ; deux
// tas, deux Chunk scellés, le même bytecode.
TEST(web_js_two_heaps_seal_the_same_bootstrap_image) {
  const BootstrapImage& image = bootstrap_image();
  REQUIRE(image.valide);
  CHECK(&image == &bootstrap_image());
  Heap h0;
  Interrupt in;
  CompileError err;
  Chunk* directe = Compiler::compile(h0, bootstrap_source_for_tests(), CompileMode::Bootstrap, in, err);
  REQUIRE(directe != nullptr);
  Heap h1, h2;
  Chunk* a = seal_bootstrap(h1, image);
  Chunk* b = seal_bootstrap(h2, image);
  REQUIRE(a != nullptr && b != nullptr);
  CHECK_EQ(ecart_de_chunks(*directe, *a), std::string(""));
  CHECK_EQ(ecart_de_chunks(*a, *b), std::string(""));
  CHECK(disassemble_for_tests(*a).size() > 10000);
  size_t noms = 0, contenus = 0;
  for (const Value& v : a->constantes)
    if (v.is_string()) ++(v.as_str()->interned() ? noms : contenus);
  CHECK(noms > 0 && contenus > 0);
  Heap h3;
  Chunk* c = compile_bootstrap(h3, in, err);
  REQUIRE(c != nullptr);
  Vm v(h3, c);
  CHECK_EQ(ev(v, u"[3, 1, 2].sort().join('') + typeof RegExp.prototype.exec"), std::string("123function"));
}

// M1 : L'AMORCE N'A AUCUN LITTÉRAL `/…/` -- la copie des motifs (produire_image,
// puis le scellement) s'exerce sur une image d'une AUTRE source, qui en porte trois.
// M2 : une image d'une source FAUTIVE n'est pas valide, et son erreur (nommée, avec
// sa ligne) est celle que seal_bootstrap rend -- le chemin de compile_bootstrap.
TEST(web_js_a_bootstrap_image_carries_its_patterns_and_its_error) {
  const std::u16string_view source = u"(function () {\n"
                                     u"  %Install('Global', 'rx', function (s) { return /a+(b)/g.global + ',' + /^x$/i.ignoreCase + ',' + /^x$/i.source + s }, 1);\n"
                                     u"})();";
  const BootstrapImage image = bootstrap_image_from_source_for_tests(source);
  REQUIRE(image.valide);
  CHECK_EQ(image.motifs.size(), size_t{3});
  Heap h0;
  Interrupt in;
  CompileError err;
  Chunk* directe = Compiler::compile(h0, source, CompileMode::Bootstrap, in, err);
  REQUIRE(directe != nullptr);
  Heap h;
  Chunk* c = seal_bootstrap(h, image, &err);
  REQUIRE(c != nullptr);
  CHECK_EQ(ecart_de_chunks(*directe, *c), std::string(""));
  CHECK(c->motifs[0].get() != image.motifs.data());   // une COPIE possédée par le Chunk
  Vm vm(h, c);
  // les littéraux s'instancient depuis les programmes COPIÉS (la RegExp.prototype de
  // l'amorce d'essai n'a ni exec ni test : on lit leurs propriétés de données).
  CHECK_EQ(ev(vm, u"rx('!')"), std::string("true,true,^x$!"));
  const BootstrapImage fautive = bootstrap_image_from_source_for_tests(u"(function () {\n  %Nope(1);\n})();");
  CHECK(!fautive.valide);
  Heap h2;
  CHECK(seal_bootstrap(h2, fautive, &err) == nullptr);
  CHECK(jstest::en_utf8(err.message).find("intrinsèque inconnue %Nope") != std::string::npos);
  CHECK_EQ(err.line, 2u);
  CHECK(!err.heap);
}

// LE PLAFOND DU TAS REFUSE LE SCELLEMENT : nullptr, rien de retenu ; et une Vm dont
// le tas a la place de construire() mais PAS de l'amorce fait NAUFRAGE -- tout
// eval() avorte, jamais une rangée de page (§12.3).
TEST(web_js_a_heap_cap_refuses_to_seal_the_bootstrap) {
  const BootstrapImage& image = bootstrap_image();
  Heap mesure;
  const size_t vide = mesure.live_bytes_for_tests();
  REQUIRE(seal_bootstrap(mesure, image) != nullptr);
  const size_t besoin = mesure.live_bytes_for_tests() - vide;
  CHECK(besoin > 10000);
  Heap petit(besoin / 2);
  CHECK(seal_bootstrap(petit, image) == nullptr);
  // construire() seul : Vm(h, nullptr) bâtit tout sauf l'amorce.
  Heap h0;
  { Vm sans(h0, nullptr); }
  const size_t base = h0.live_bytes_for_tests();
  Heap h(base + besoin / 2);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"1"), std::string("ABORT"));
  Heap large(base + 64u * besoin);
  Vm entiere(large);
  CHECK_EQ(ev(entiere, u"[1, 2].length"), std::string("2"));
}

// SANS NOM DANS LA TABLE LATÉRALE, LE MESSAGE DE LA PHASE A : la recherche par pc
// est EXACTE -- l'entrée d'un appel nommé plus loin ne nomme pas celui-ci.
TEST(web_js_an_unnamed_call_keeps_the_phase_a_message) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(jstest::ev_err(vm, u"var f; f(); ({}).g()"), std::string("TypeError: undefined n'est pas une fonction"));
  CHECK_EQ(jstest::ev_err(vm, u"var o = {}; o['k'](); o.k()"), std::string("TypeError: undefined n'est pas une fonction"));
}

// RONDE 1 (I2) : EN MODE AMORCE, UN NOM LIBRE EST UNE ERREUR DE COMPILATION. La
// résolution y est statique : chaque nom lu ou écrit doit être déclaré dans une
// portée englobante DE L'AMORCE (paramètre, var, fonction, let/const ou catch
// ouverts, nom d'une expression de fonction, `arguments`) -- jamais dans le
// programme de tête, dont les noms SONT des globaux. Le défaut de la revue : un
// paramètre d'une fonction SŒUR (`genre` de `fabriquer`, lu dans `toString`)
// passait l'ancien garde par ensemble plat, et lisait le global `genre`.
TEST(web_js_the_bootstrap_compiler_refuses_a_free_name) {
  Heap h;
  Interrupt in;
  CompileError err;
  auto refuse = [&](std::u16string_view src, const char* nom) {
    err = CompileError{};
    const bool nul = Compiler::compile(h, src, CompileMode::Bootstrap, in, err) == nullptr;
    if (!nul) std::printf("    compilée à tort : %s\n", jstest::en_utf8(src).c_str());
    return nul && jstest::en_utf8(err.message).find(nom) != std::string::npos;
  };
  CHECK(refuse(u"(function () { function fabriquer(genre) { return genre }"
               u" function toString() { return genre } fabriquer(1); toString() })()", "genre"));
  CHECK(refuse(u"(function () { return undefined })()", "undefined"));
  CHECK(refuse(u"(function () { x = 1 })()", "x"));
  CHECK(refuse(u"(function () { return typeof Object })()", "Object"));
  CHECK(refuse(u"var t = 1; (function () { return t })()", "t"));          // le programme de tête est global
  CHECK(refuse(u"let l = 1; (function () { return l })()", "l"));          // ses let/const aussi (le maillon lexical partagé)
  CHECK(refuse(u"let m = 1; m", "m"));
  // Ronde 2 (N2) : chacune des deux gardes de declare_dans a son cas -- le nom propre
  // ne vaut que pour une EXPRESSION de fonction (celui d'une déclaration de tête est un
  // global) ; `arguments` ne se déclare pas dans une fléchée (au programme de tête : global).
  CHECK(refuse(u"function f() { return f }", "f"));
  CHECK(refuse(u"(() => arguments)()", "arguments"));
  // Ronde 2 (N1) : une fermeture d'un `finally`, compilée d'abord dans la COPIE d'un saut
  // sortant d'un bloc let ou d'un catch, ne voit pas ces noms -- à l'exécution leur
  // portée est déjà dépilée. Trois sources : let + return, catch + return, let + break.
  CHECK(refuse(u"(function () { try { { let b = 1; if (b) return 0 } } finally { (function () { return b })() } })()", "b"));
  CHECK(refuse(u"(function () { try { throw 1 } catch (b) { return 0 } finally { (function () { return b })() } })()", "b"));
  CHECK(refuse(u"(function () { for (;;) { try { { let b = 1; if (b) break } } finally { (function () { return b })() } } })()", "b"));
  // Ronde 3 (N3) : la copie d'un `break` sortant d'une boucle `for (let …)` ne doit pas
  // laisser la portée de la boucle ouverte APRÈS elle (lexicales_ rendue à sa profondeur).
  CHECK(refuse(u"(function () { for (let i = 0; i < 2; i++) { try { if (i) break } finally { } } (function () { return i })() })()", "i"));
  CHECK(refuse(u"(function () { { let b = 1 } return b })()", "b"));       // un let d'un bloc FERMÉ
  CHECK(refuse(u"(function () { try {} catch (e) {} return e })()", "e"));
  CHECK(refuse(u"(function () { var o = {}; with (o) {} })()", "with"));
  CHECK(refuse(u"(function () { var eval = 1; eval('1') })()", "eval"));
  // Ce qui est déclaré dans une portée englobante de l'amorce se résout.
  err = CompileError{};
  Chunk* c = Compiler::compile(h,
      u"(function () {"
      u"  var a = 1; function f(p) { var q = p; return function g() { return a + p + q + g.length + arguments.length } }"
      u"  try { throw 1 } catch (e) { (function () { return e })() }"
      u"  { let b = 2; (function () { return b })() }"
      u"  var h = function nomme() { return nomme }; var k = () => arguments;"
      u"  try { try { throw 1 } catch (e) { if (e) return 0; (function () { return e })() } } finally { }"   // ronde 3 (N4)
      u"  return v; var v;"
      u"})()", CompileMode::Bootstrap, in, err);
  if (c == nullptr) std::printf("    refusée à tort, ligne %u : %s\n", err.line, jstest::en_utf8(err.message).c_str());
  CHECK(c != nullptr);
}

// RONDE 2 (N1, O1) : LA COPIE D'UN `finally` voit la portée de son `try`, pas celle
// du saut qui la déclenche. En script ordinaire, la fermeture du finally lit le
// global (node : GLOBAL pour les trois formes) ; et la fonction de bloc du finally
// (annexe B.3.3) est remontée comme sur le chemin sans saut (node : function, les deux).
TEST(web_js_a_finally_copy_sees_the_scope_of_its_try) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var b = 'GLOBAL', out; (function () { try { { let b = 1; if (b) return 0 } }"
                  u" finally { out = (function () { return b })() } })(); out"), std::string("GLOBAL"));
  CHECK_EQ(ev(vm, u"var e = 'GLOBAL', out2; (function () { try { throw 1 } catch (e) { return 0 }"
                  u" finally { out2 = (function () { return e })() } })(); out2"), std::string("GLOBAL"));
  CHECK_EQ(ev(vm, u"var out3; (function () { for (;;) { try { { let b = 1; if (b) break } }"
                  u" finally { out3 = (function () { return b })() } } })(); out3"), std::string("GLOBAL"));
  CHECK_EQ(ev(vm, u"var r; function f(){ try { { let g = 1; if (g) return 0 } } finally { { function g(){} } r = typeof g } }"
                  u" f(); r"), std::string("function"));
  CHECK_EQ(ev(vm, u"var r2; function f2(){ try { { let g = 1; } } finally { { function g(){} } r2 = typeof g } }"
                  u" f2(); r2"), std::string("function"));
}

// --- 12b : les descripteurs (defineProperty, create, getOwnPropertyDescriptor) en
// JavaScript autour de %DefineOwn, et les mutateurs d'indice hérités ---

TEST(web_js_define_property_follows_8_12_9) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {}; Object.defineProperty(o, 'x', {value: 1}); var d = Object.getOwnPropertyDescriptor(o, 'x');"
                  u" '' + d.value + d.writable + d.enumerable + d.configurable"), std::string("1falsefalsefalse"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(o, 'x', {value: 1}); 'ok'"), std::string("ok"));     // SameValue : pas de changement
  CHECK_EQ(ev(vm, u"Object.defineProperty(o, 'x', {value: 2})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var v = 0; var p = {}; Object.defineProperty(p, 'q', {get: function(){ return 5 }, set: function(x){ v = x },"
                  u" configurable: true}); p.q = 3; '' + p.q + v"), std::string("53"));
  CHECK_EQ(ev(vm, u"Object.defineProperty({}, 'y', {get: 1})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty({}, 'y', {get: function(){}, value: 1})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(1, 'y', {})"), std::string("THROW"));
}

// CHAQUE REJET ET CHAQUE CONVERSION DE §8.12.9, un par ligne (attendus : node v20).
TEST(web_js_define_property_each_step_of_8_12_9) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = Object.preventExtensions({}); Object.defineProperty(o, 'x', {value: 1})"), std::string("THROW"));   // 3
  CHECK_EQ(ev(vm, u"var o1 = {}; Object.defineProperty(o1, 'x', {get: function(){ return 1 }}); var d = Object.getOwnPropertyDescriptor(o1, 'x');"
                  u" '' + typeof d.get + typeof d.set + d.enumerable + d.configurable + ('value' in d)"),
           std::string("functionundefinedfalsefalsefalse"));                                                         // 4.b
  CHECK_EQ(ev(vm, u"Object.defineProperty(o1, 'x', {configurable: true})"), std::string("THROW"));                // 7.a
  CHECK_EQ(ev(vm, u"Object.defineProperty(o1, 'x', {enumerable: true})"), std::string("THROW"));                  // 7.b
  CHECK_EQ(ev(vm, u"Object.defineProperty(o1, 'x', {enumerable: false}); 'ok'"), std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(o1, 'x', {value: 1})"), std::string("THROW"));                         // 9.a
  CHECK_EQ(ev(vm, u"var o2 = {x: 1}; Object.defineProperty(o2, 'x', {get: function(){ return 2 }}); var d2 = Object.getOwnPropertyDescriptor(o2, 'x');"
                  u" '' + d2.enumerable + d2.configurable + typeof d2.set + o2.x"), std::string("truetrueundefined2"));   // 9.b
  CHECK_EQ(ev(vm, u"Object.defineProperty(o2, 'x', {value: 3}); var d3 = Object.getOwnPropertyDescriptor(o2, 'x');"
                  u" '' + d3.value + d3.writable + d3.enumerable + d3.configurable + ('get' in d3)"), std::string("3falsetruetruefalse"));   // 9.c
  CHECK_EQ(ev(vm, u"var o3 = {}; Object.defineProperty(o3, 'k', {value: 1}); Object.defineProperty(o3, 'k', {writable: true})"),
           std::string("THROW"));                                                                                       // 10.a.i
  CHECK_EQ(ev(vm, u"Object.defineProperty(o3, 'n', {value: NaN}); Object.defineProperty(o3, 'n', {value: NaN}); 'ok'"), std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(o3, 'z', {value: 0}); Object.defineProperty(o3, 'z', {value: -0})"), std::string("THROW"));   // 10.a.ii
  CHECK_EQ(ev(vm, u"Object.defineProperty(o3, 'w', {value: 1, writable: true}); Object.defineProperty(o3, 'w', {value: 2});"
                  u" Object.defineProperty(o3, 'w', {writable: false}); '' + o3.w + Object.getOwnPropertyDescriptor(o3, 'w').writable"),
           std::string("2false"));
  CHECK_EQ(ev(vm, u"var g = function(){}, s = function(){}; var o4 = {}; Object.defineProperty(o4, 'a', {get: g, set: s});"
                  u" Object.defineProperty(o4, 'a', {get: g, set: s}); 'ok'"), std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(o4, 'a', {set: function(){}})"), std::string("THROW"));               // 11.a.i
  CHECK_EQ(ev(vm, u"Object.defineProperty(o4, 'a', {get: function(){}})"), std::string("THROW"));               // 11.a.ii
  CHECK_EQ(ev(vm, u"Object.defineProperty(o4, 'a', {}); 'ok'"), std::string("ok"));                                // 5
  CHECK_EQ(ev_err(vm, u"Object.defineProperty(o3, 'k', {value: 2})").rfind("TypeError", 0), 0u);
}

// §12.9 : les attributs porteurs, maintenant ATTAQUABLES par defineProperty.
TEST(web_js_define_property_cannot_turn_a_load_bearing_property_into_an_accessor) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.defineProperty(function(){}, 'prototype', {get: function(){}})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(function(a){}, 'length', {value: 3})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty([], 'length', {get: function(){}})"), std::string("THROW"));
}

TEST(web_js_define_property_on_arrays_and_arguments) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3]; Object.defineProperty(a, 'length', {value: 1}); a.length + ',' + (1 in a)"), std::string("1,false"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(a, 'length', {writable: false}); a[5] = 1; '' + a.length + (5 in a)"), std::string("1false"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(a, 5, {value: 1})"), std::string("THROW"));
  CHECK_EQ(ev_err(vm, u"Object.defineProperty([], 'length', {value: -1})").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"var b = [1, 2, 3]; Object.defineProperty(b, 1, {get: function(){ return 'g' }}); b[1] + b.length + b[2]"), std::string("g33"));
  CHECK_EQ(ev(vm, u"function f(a){ Object.defineProperty(arguments, 0, {value: 7}); return a } f(1)"), std::string("7"));
  CHECK_EQ(ev(vm, u"function g(a){ Object.defineProperty(arguments, 0, {get: function(){ return 9 }}); a = 3; return arguments[0] } g(1)"),
           std::string("9"));
  // L'accesseur a DÉLIÉ l'indice : une `value` posée ensuite ne touche plus `a` (node : « 15 »).
  CHECK_EQ(ev(vm, u"function g2(a){ Object.defineProperty(arguments, 0, {get: function(){ return 9 }, configurable: true});"
                  u" Object.defineProperty(arguments, 0, {value: 5}); return '' + a + arguments[0] } g2(1)"), std::string("15"));
  CHECK_EQ(ev(vm, u"var s = new String('ab'); Object.defineProperty(s, 0, {value: 'z'})"), std::string("THROW"));
  // Un accesseur d'indice PROPRE juste après la partie dense : l'ajout en queue d'op_elem
  // ne doit pas écrire sa valeur -- son mutateur est appelé (node : « 94g »).
  CHECK_EQ(ev(vm, u"var c = [0, 1, 2], log = ''; Object.defineProperty(c, 3, {set: function(v){ log += v }, get: function(){ return 'g' },"
                  u" configurable: true}); c[3] = 9; log + c.length + c[3]"), std::string("94g"));
}

// §15.4.5.1 et §10.6 en détail (attendus : node v20). La troncature s'arrête au premier
// indice non configurable, et `writable: false` tient quand même ; un `arguments` délié
// par `writable: false` garde la valeur de la LIAISON (le correctif d'ES2015 au texte
// d'ES5.1, comme le gel de 11c).
TEST(web_js_define_property_on_length_indices_arguments_and_string_boxes) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var aa = [1,2,3]; Object.defineProperty(aa, 'length', {value: 1, writable: false});"
                  u" '' + aa.length + Object.getOwnPropertyDescriptor(aa, 'length').writable"), std::string("1false"));
  CHECK_EQ(ev(vm, u"var bb = [1,2,3]; Object.defineProperty(bb, 1, {value: 9, configurable: false}); var rr;"
                  u" try { Object.defineProperty(bb, 'length', {value: 0, writable: false}) } catch (e) { rr = e instanceof TypeError }"
                  u" '' + rr + bb.length + Object.getOwnPropertyDescriptor(bb, 'length').writable"), std::string("true2false"));
  CHECK_EQ(ev(vm, u"'' + Object.defineProperty([], 'length', {value: '2'}).length"), std::string("2"));
  CHECK_EQ(ev(vm, u"Object.defineProperty([], 'length', {value: 1.5})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"Object.defineProperty([], 'length', {value: 1, configurable: true})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var cc = [1]; Object.defineProperty(cc, 'length', {writable: false}); Object.defineProperty(cc, 'length', {value: 1}); 'ok'"),
           std::string("ok"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(cc, 'length', {value: 2})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var dd = []; Object.defineProperty(dd, 3, {value: 1}); '' + dd.length"), std::string("4"));
  CHECK_EQ(ev(vm, u"function h(a){ a = 2; Object.defineProperty(arguments, 0, {writable: false}); a = 5; return arguments[0] } h(1)"),
           std::string("2"));
  CHECK_EQ(ev(vm, u"function k(a){ Object.defineProperty(arguments, 0, {enumerable: false}); a = 4; return arguments[0] } k(1)"),
           std::string("4"));
  CHECK_EQ(ev(vm, u"function m(a){ a = 3; Object.defineProperty(arguments, 0, {value: 3}); a = 6; return arguments[0] } m(1)"),
           std::string("6"));
  CHECK_EQ(ev(vm, u"var s2 = new String('ab'); Object.defineProperty(s2, 0, {value: 'a'}); Object.defineProperty(s2, 'length', {value: 2});"
                  u" var e = Object.getOwnPropertyDescriptor(s2, 1); '' + e.value + e.writable + e.enumerable + e.configurable"),
           std::string("bfalsetruefalse"));
  // §8.12.9 étape 6 : rien n'est écrit -- aucune propriété réelle ne double une virtuelle (node : 3).
  CHECK_EQ(ev(vm, u"'' + Object.getOwnPropertyNames(s2).length"), std::string("3"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(new String('ab'), 'length', {value: 3})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var l = Object.getOwnPropertyDescriptor([1,2], 'length'); '' + l.value + l.writable + l.enumerable + l.configurable"),
           std::string("2truefalsefalse"));
  CHECK_EQ(ev(vm, u"function q(a){ a = 8; return Object.getOwnPropertyDescriptor(arguments, 0).value } q(1)"), std::string("8"));
  CHECK_EQ(ev(vm, u"typeof Object.getOwnPropertyDescriptor({}, 'x')"), std::string("undefined"));
}

// REVIEW FOCUS N° 4 : le descripteur est lu EN ENTIER avant la seule écriture.
TEST(web_js_define_property_reads_the_whole_descriptor_before_writing) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {}; var r = 'aucune'; try { Object.defineProperty(o, 'x', { value: 1, get get(){ throw 'G' } }) }"
                  u" catch (e) { r = e } r + ',' + ('x' in o)"), std::string("G,false"));
  CHECK_EQ(ev(vm, u"var p = {}; try { Object.defineProperties(p, { a: {value: 1}, b: { get get(){ throw 1 } } }) } catch (e) {}"
                  u" 'a' in p"), std::string("false"));
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty({}, 'k', { get enumerable(){ log += 'e'; return 1 }, get configurable(){ log += 'c' },"
                  u" get value(){ log += 'v' }, get writable(){ log += 'w' } }); log"), std::string("ecvw"));   // l'ordre de §8.10.5
}

TEST(web_js_create_and_get_own_property_descriptor) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var p = {x: 1}; var o = Object.create(p, {y: {value: 2, enumerable: true}});"
                  u" '' + o.x + o.y + Object.keys(o)[0] + Object.keys(o).length + (Object.getPrototypeOf(o) === p)"),
           std::string("12y1true"));   // pas `+ Object.keys(o)` : un tableau en chaîne attend Array.prototype.toString (12c)
  CHECK_EQ(ev(vm, u"typeof Object.create(null).toString"), std::string("undefined"));
  CHECK_EQ(ev(vm, u"Object.create(1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor([7], 0); '' + d.value + d.writable + d.configurable"), std::string("7truetrue"));
  CHECK_EQ(ev(vm, u"var log = ''; try { Object.getOwnPropertyDescriptor(1, { toString: function(){ log += 't' } }) } catch (e) {} log"),
           std::string(""));   // le type de O AVANT ToString(P)
  CHECK_EQ(ev(vm, u"({}).toLocaleString()"), std::string("[object Object]"));
  CHECK_EQ(ev(vm, u"var t = Object.create({}, {a: {value: 1, enumerable: true}, b: {get: function(){ return 2 }}}); '' + t.a + t.b + Object.keys(t).length"),
           std::string("121"));
  CHECK_EQ(ev(vm, u"Object.defineProperties({}, 'ab')"), std::string("THROW"));   // ToObject : '0' et '1' ne sont pas des objets
}

// R5 / décision contestée n° 4 : un mutateur d'indice HÉRITÉ est appelé.
TEST(web_js_an_inherited_index_setter_is_called_by_an_array_write) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(Object.getPrototypeOf([]), '3', {set: function(v){ log += v }, configurable: true});"
                  u" var a = [0, 1, 2]; a[3] = 9; delete Object.getPrototypeOf([])[3]; log + a.length"), std::string("93"));
}

// LES REPORTS DE 11a ET 11c : le chemin d'ecrire() (clé chaîne) voit aussi la chaîne ;
// une donnée héritée non inscriptible bloque l'écriture ; et ES5.1 §8.12.4 étape 7 /
// §8.12.5 étape 5 appellent le mutateur hérité AVANT la règle de `length` non
// inscriptible, qui n'est que celle de [[DefineOwnProperty]] (§15.4.5.1 étape 4.b,
// atteinte à l'étape 6 seulement) -- node v20 rend « 91false ».
TEST(web_js_an_inherited_index_property_rules_an_absent_index_of_an_array) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(Object.getPrototypeOf([]), '3', {set: function(v){ log += v }, configurable: true});"
                  u" var a = [0, 1, 2]; a['3'] = 8; delete Object.getPrototypeOf([])[3]; log + a.length"), std::string("83"));
  CHECK_EQ(ev(vm, u"Object.defineProperty(Object.getPrototypeOf([]), '1', {value: 'p', writable: false, configurable: true});"
                  u" var b = [0]; b[1] = 5; b['1'] = 6; var r = '' + b.length + b[1] + b.hasOwnProperty(1);"
                  u" delete Object.getPrototypeOf([])[1]; r"), std::string("1pfalse"));
  CHECK_EQ(ev(vm, u"var log4 = ''; Object.defineProperty(Object.getPrototypeOf([]), '5', {set: function(v){ log4 += v }, configurable: true});"
                  u" var c = [1]; Object.defineProperty(c, 'length', {writable: false}); c[5] = 9; c[6] = 7;"
                  u" var r = log4 + c.length + (6 in c); delete Object.getPrototypeOf([])[5]; r"), std::string("91false"));
  // Une clé d'indice venue de la partie DENSE du prototype (le gel la déspécialise :
  // reinserer, pas push_property) compte aussi pour has_index_keys (node : « 0pfalse »).
  Heap h2;
  Vm gele(h2);
  CHECK_EQ(ev(gele, u"var P = Object.getPrototypeOf([]); P[0] = 'p'; Object.freeze(P); var d = []; d[0] = 5; d['0'] = 6;"
                    u" d.length + d[0] + d.hasOwnProperty(0)"), std::string("0pfalse"));
}

// Le report de vm.cpp:519-527 : une fonction globale qui « redéclare » une
// donnée HÉRITÉE non configurable devient une propriété propre CONFIGURABLE (§10.5 5.f).
TEST(web_js_a_global_function_over_an_inherited_non_configurable_is_a_put) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"Object.defineProperty(Object.prototype, 'kk', {value: 1, writable: true, enumerable: true, configurable: false}); 0") == "0");
  CHECK_EQ(ev(vm, u"function kk(){} Object.getOwnPropertyDescriptor(this, 'kk').configurable"), std::string("true"));
}

TEST(web_js_apply_reads_an_array_like_with_accessors_through_the_bootstrap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(a, b){ return a + b } f.apply(null, { get length(){ return 2 }, 0: 1, get 1(){ return 2 } })"), std::string("3"));
  CHECK_EQ(ev(vm, u"var log = ''; f.apply(null, { get length(){ log += 'L'; return 1 }, get 0(){ log += '0'; return 1 } }); log"), std::string("L0"));
  // L'aide écrit par %DenseAppend, jamais par [[Put]] : un mutateur d'indice posé sur
  // Array.prototype n'est pas appelé (discrimination (d) du brief : `a[i] = …` l'appelle).
  CHECK_EQ(ev(vm, u"var log5 = ''; Object.defineProperty(Object.getPrototypeOf([]), '0', {set: function(v){ log5 += 's' }, configurable: true});"
                  u" var r = f.apply(null, { get length(){ return 2 }, 0: 1, 1: 2 }) + log5; delete Object.getPrototypeOf([])[0]; r"),
           std::string("3"));
  // Hors de l'instruction (le tremplin) : un `apply` déplié par un autre `apply`, et par `call`.
  CHECK_EQ(ev(vm, u"f.apply.apply(f, [null, { get length(){ return 2 }, 0: 'a', 1: 'b' }])"), std::string("ab"));
  CHECK_EQ(ev(vm, u"Function.prototype.apply.call(f, null, { length: { valueOf: function(){ return 2 } }, 0: 3, 1: 4 })"), std::string("7"));
  // La borne du chemin en données (kMaxArgumentsApply) vaut aussi pour l'aide.
  CHECK_EQ(ev_err(vm, u"f.apply(null, { get length(){ return 1e6 } })").rfind("RangeError", 0), 0u);
  // ... AVANT de lire le moindre indice, comme le chemin en données (le choix du moteur :
  // node, dont la borne est plus haute, lirait).
  CHECK_EQ(ev(vm, u"var lu = ''; try { f.apply(null, { get length(){ return 1e6 }, get 0(){ lu += 'x' } }) } catch (e) {} lu"),
           std::string(""));
}
