// LA BIBLIOTHÈQUE -- String et String.prototype (tâche 11e de la phase B).
// N'inclut que harness.hpp et js_eval.hpp (couches.py, _test_js_interdit).
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

TEST(web_js_string_methods_follow_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abcabc'.indexOf('c') + ',' + 'abcabc'.lastIndexOf('c') + ',' + 'abc'.indexOf('c', 5)"), std::string("2,5,-1"));
  CHECK_EQ(ev(vm, u"'undefined'.indexOf() + ',' + 'abc'.lastIndexOf('a', NaN)"), std::string("0,0"));
  CHECK_EQ(ev(vm, u"'abc'.slice(1) + 'abc'.slice(0, NaN) + '|' + 'abc'.slice(-2) + 'abc'.substring(2, 0) + 'abcd'.substr(1, 2) + 'abc'.substr(-1)"),
           std::string("bc|bcabbcc"));
  CHECK_EQ(ev(vm, u"'abc'.charAt(1) + 'abc'.charCodeAt(0) + '[' + 'abc'.charAt(9) + ']'"), std::string("b97[]"));
  CHECK_EQ(ev(vm, u"String.fromCharCode(65, 66.7, 65536 + 67)"), std::string("ABC"));
  CHECK_EQ(ev(vm, u"String() + '|' + String(undefined) + '|' + String(null) + '|' + String(12)"), std::string("|undefined|null|12"));
  CHECK_EQ(ev(vm, u"typeof new String('a') + new String('ab').length + (new String('a') == 'a')"), std::string("object2true"));
  CHECK_EQ(ev(vm, u"'  \\u00A0x y\\uFEFF\\n'.trim()"), std::string("x y"));
  // Le reste `ToString` sur un OBJET (par le répartiteur ; `[2]` attendrait Array.prototype.toString, 12c).
  CHECK_EQ(ev(vm, u"'a'.concat(1, null, { toString: function(){ return '2' } })"), std::string("a1null2"));
  CHECK_EQ(ev(vm, u"String.prototype.toString.call({})"), std::string("THROW"));   // non générique
  CHECK_EQ(ev(vm, u"String.prototype.trim.call(null)"), std::string("THROW"));     // CheckObjectCoercible
  CHECK_EQ(ev(vm, u"String.prototype.trim.call(12)"), std::string("12"));
  CHECK_EQ(ev(vm, u"'a'.localeCompare('b') < 0"), std::string("true"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b).
  CHECK_EQ(ev(vm, u"var p = String.prototype; String.prototype = 1; '' + (String.prototype === p) + (p.constructor === String)"),
           std::string("truetrue"));
}

TEST(web_js_string_case_conversion_is_unicode) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'straße'.toUpperCase()"), std::string("STRASSE"));
  CHECK_EQ(ev(vm, u"'\\u0130'.toLowerCase().length"), std::string("2"));
  CHECK_EQ(ev(vm, u"'ÉTÉ'.toLocaleLowerCase()"), std::string("été"));
  CHECK_EQ(ev(vm, u"'\\u0391\\u03A3'.toLowerCase() === '\\u03B1\\u03C3'"), std::string("true"));   // §20.1 n° 3
}

// REVIEW FOCUS N° 1 : le receveur converti PAR LE RÉPARTITEUR (§9.4), avant
// l'argument, une fois chacun, à travers `call` -- sans une trame C++ de plus.
TEST(web_js_string_the_dispatcher_converts_this_then_the_argument_once_each) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; var r = String.prototype.indexOf.call("
                  u"{ toString: function(){ log += 't'; return 'abc' } },"
                  u" { toString: function(){ log += 'a'; return 'b' } }); r + log"), std::string("1ta"));
  // Sous torture, et avec un arrêt à chaque consultation : ni perdu, ni rejoué.
  Heap h2;
  h2.set_gc_stress_for_tests(true);
  Vm vm2(h2);
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm2.eval(u"var log = ''; for (var i = 0; i < 10; i++) String.prototype.indexOf.call("
                          u"{ toString: function(){ log += 't'; return 'abc' } }, { toString: function(){ log += 'a'; return 'b' } });"
                          u" log", in);
  for (int k = 0; c.kind == Completion::Kind::Interrupted && k < 100000; ++k) {
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm2.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("tatatatatatatatatata"));
}

// REVIEW FOCUS N° 5 : un natif interrompu EN BOUCLE rend la main, et la reprise
// rend le bon résultat. 2^23 = Str::kMaxLength unités, un `Stop` qui tombe
// pendant le parcours (la 2e consultation : ~512 polls, alors que la machine
// n'a fait que quelques instructions -- et le natif en fait 8 192).
TEST(web_js_string_index_of_on_8_mi_units_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"s.indexOf('b')", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(appels >= 2);
  Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), -1.0);
}

TEST(web_js_string_natives_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = ''; for (var i = 0; i < 20; i++) r += ('x' + i).toUpperCase().slice(0, 1) + 'ab'.charAt(i % 2); r.length"),
           std::string("40"));
}

// --- DÉPLACÉS DE 11a ET 11b : ils lisent `String.prototype`, qui n'existe comme
// EXPRESSION qu'ici. Le code qu'ils exercent (lire, trouver, ecrire, supprimer,
// for-in d'une Box String, push_frame ; Object.prototype.toString d'une
// primitive) est livré par 11a et 11b. ---

TEST(web_js_string_a_primitive_finds_its_own_prototype_without_a_wrapper) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.f = function(){ return 'S' + this.length }; 'abc'.f()"), std::string("S3"));
}

TEST(web_js_string_a_non_strict_function_sees_a_boxed_this) {
  Heap h;
  Vm vm(h);
  // ES5.1 §10.4.3 étape 3 : ToObject(this) pour du code NON strict (§5.3 : tout l'est).
  CHECK_EQ(ev(vm, u"String.prototype.t = function(){ return typeof this }; 'a'.t()"), std::string("object"));
  CHECK_EQ(ev(vm, u"String.prototype.u = () => typeof this; 'a'.u()"), std::string("object"));   // le this LEXICAL : le global
}

TEST(web_js_string_a_string_box_has_virtual_read_only_indices_and_length) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.self = function(){ return this }; var b = 'xy'.self();"
                  u" var r = typeof b; r += b.length; r += b[1]; b[1] = 'z'; r += b[1];"
                  u" r += delete b[0]; r += delete b.length; b.length = 9; r += b.length;"
                  u" var k = ''; for (var p in b) k += p; r + k"),
           std::string("object2yyfalsefalse201self"));
  CHECK_EQ(ev(vm, u"var c = 'ab'.self(); ('1' in c) + ',' + ('2' in c) + ',' + ('length' in c)"),
           std::string("true,false,true"));
}

TEST(web_js_string_object_prototype_to_string_of_a_primitive_does_not_box) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var t = ({}).toString; String.prototype.t = t; 'x'.t()"), std::string("[object String]"));
}

TEST(web_js_string_a_string_box_survives_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'amorce collecte DANS le constructeur (125 fois sous torture, 12a) : seul l'écart compte.
  const size_t apres_amorce = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"String.prototype.self = function(){ return this }; var s = 0;"
                  u" for (var i = 0; i < 40; i++) { var b = ('a' + i).self(); s += b.length + (b[0] === 'a' ? 1 : 0) }"
                  u" var r; with ('xyz') { r = length } s + r"), std::string("153"));
  CHECK(h.collections_for_tests() - apres_amorce > 100);
}

// REPORT DE 11a : mille lectures d'une MÉTHODE du prototype n'allouent pas mille Box
// (`'xy'.length` prend le chemin direct de `lire`, qui ne consulte jamais le prototype).
TEST(web_js_string_a_prototype_method_read_does_not_box_the_primitive) {
  Heap h;
  Vm vm(h);
  // LIRE la méthode (sans l'appeler) puis appeler charCodeAt (un nombre) : aucune Box, aucune chaîne.
  REQUIRE(ev(vm, u"var f = 'xy'.charAt; var m = 0; for (var i = 0; i < 10; i++) { f = 'xy'.charAt; m += 'xy'.charCodeAt(1) } m") == "1210");
  const size_t avant = h.cells_for_tests();
  CHECK_EQ(ev(vm, u"var m = 0; for (var i = 0; i < 1000; i++) { f = 'xy'.charAt; m += 'xy'.charCodeAt(1) } m"),
           std::string("121000"));
  // +2 : le chunk et la chaîne du résultat de ev ; mille Box seraient +1000.
  CHECK(h.cells_for_tests() <= avant + 4);
}

// REPORT DE 11d : la propagation de `Construit` par le tremplin.
TEST(web_js_string_new_through_a_bound_constructor_makes_a_box) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"typeof new (String.bind(null))('x')"), std::string("object"));
  CHECK_EQ(ev(vm, u"new (String.bind(null))('x') + ''"), std::string("x"));
  // L'argument OBJET force le TREMPLIN (une conversion qui fait tourner du JS) : c'est son `Construit`.
  CHECK_EQ(ev(vm, u"var o = new (String.bind(null))({ toString: function(){ return 'y' } }); typeof o + o.length + o"),
           std::string("object1y"));
}

TEST(web_js_string_remaining_edge_cases) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abc'.charCodeAt(5) !== 'abc'.charCodeAt(5)"), std::string("true"));
  CHECK_EQ(ev(vm, u"'abc'.slice(1, undefined) + '|' + 'abc'.substring(1, undefined) + '|' + 'abcd'.substr(1, undefined)"),
           std::string("bc|bc|bcd"));
  CHECK_EQ(ev(vm, u"'ab'.toString() + new String('cd').valueOf() + String.prototype.toString.call(new String('e'))"),
           std::string("abcde"));
  CHECK_EQ(ev(vm, u"'a'.localeCompare('a') + ',' + 'b'.localeCompare('a') + ',' + 'a'.localeCompare('ab')"),
           std::string("0,1,-1"));
  CHECK_EQ(ev(vm, u"'abcabc'.lastIndexOf('c', 3) + ',' + 'abc'.lastIndexOf('') + ',' + 'abc'.indexOf('', 9)"),
           std::string("2,3,3"));
  CHECK_EQ(ev(vm, u"String.length + ',' + String.fromCharCode.length + ',' + String.prototype.slice.length"),
           std::string("1,1,2"));
}

// 8 Mi unités de concaténation : la limite est une RangeError, pas un plantage.
TEST(web_js_string_concat_beyond_the_maximum_length_throws) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 8388608) s += s; s.length") == "8388608");
  CHECK_EQ(ev(vm, u"s.concat('b')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"s.toUpperCase().length"), std::string("8388608"));
}

// DISCRIMINE LA GARDE D'`ecrire` sur une Box String (11a, g) : écrire un indice
// ou `length` virtuels ne crée AUCUNE propriété propre (le cas déplacé de 11a
// relit b[1] et b.length, que `lire` sert depuis le virtuel -- aveugle à la garde).
TEST(web_js_string_writing_a_virtual_property_of_a_string_box_creates_nothing) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String.prototype.self = function(){ return this }; var b = 'xy'.self();"
                  u" b[1] = 'z'; b.length = 9; b[7] = 'q';"
                  u" Object.keys(b).length + ',' + Object.getOwnPropertyNames(b).length"),
           std::string("3,4"));
}

// --- 12b : split et replace, des habillages JavaScript (§15.5.4.14, §15.5.4.11) ---

TEST(web_js_string_split_and_replace_with_a_string) {
  Heap h;
  Vm vm(h);
  // Un tableau n'est pas mis en chaîne ici (Array.prototype.toString arrive en 12c) : élément et longueur.
  CHECK_EQ(ev(vm, u"'a,b,,c'.split(',').length + '|' + 'abc'.split('').length + '|' + 'abc'.split().length + '|'"
                  u" + 'a,b'.split(',', 1)[0] + 'a,b'.split(',', 1).length"),
           std::string("4|3|1|a1"));
  CHECK_EQ(ev(vm, u"var log = ''; 'a,b'.split({ toString: function(){ log += 's'; return ',' } }, { valueOf: function(){ log += 'l'; return 2 } }); log"),
           std::string("ls"));   // §15.5.4.14 : limit AVANT separator
  CHECK_EQ(ev(vm, u"'aXbX'.replace('X', '-') + '|' + 'abc'.replace('b', '[$&$`$\\']') + '|' + 'a$b'.replace('$', '$$')"),
           std::string("a-bX|a[bac]c|a$b"));
  CHECK_EQ(ev(vm, u"'abc'.replace('b', function(m, p, s){ return m + p + s.length })"), std::string("ab13c"));
  CHECK_EQ(ev(vm, u"String.prototype.split.call(null)"), std::string("THROW"));
  // Les bords (attendus : node v20) : limit négatif (ToUint32), chaîne vide, séparateur
  // égal à la chaîne ; `$1` sans capture reste tel quel, `$0` aussi ; motif absent.
  CHECK_EQ(ev(vm, u"'a,b'.split(',', -1).length + '|' + ''.split('').length + '|' + ''.split(',').length + '|' + 'ab'.split('ab').length"
                  u" + '|' + 'aXbXc'.split('X', 2)[1]"), std::string("2|0|1|2|b"));
  CHECK_EQ(ev(vm, u"'abc'.replace('', '-') + '|' + 'abc'.replace('c', '$1$') + '|' + 'abc'.replace('x', 'y') + '|' + 'abc'.replace('b', '$0$\\'')"),
           std::string("-abc|ab$1$|abc|a$0cc"));
}

// LE REPORT DE 11a : PutValue sur une PRIMITIVE (ES5.1 §8.7.2 étapes 5-6) appelle le
// mutateur HÉRITÉ, avec la primitive pour `this` (enveloppée par le code non strict) ;
// une propriété PROPRE de la primitive (indice, `length`) bloque l'écriture.
TEST(web_js_string_an_inherited_setter_is_called_on_a_primitive_base) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(String.prototype, 'q', {set: function(v){ log += typeof this + v }, configurable: true});"
                  u" 's'.q = 3; 's'['q'] = 4; log"), std::string("object3object4"));
  CHECK_EQ(ev(vm, u"var log2 = ''; Object.defineProperty(String.prototype, '0', {set: function(v){ log2 += v }, configurable: true});"
                  u" 'abc'[0] = 1; ''[0] = 2; log2"), std::string("2"));
  CHECK_EQ(ev(vm, u"var log3 = ''; Object.defineProperty(Number.prototype, 'r', {set: function(v){ log3 += (this instanceof Number) + ',' + v },"
                  u" configurable: true}); (5).r = 1; true.r = 2; log3"), std::string("true,1"));
  CHECK_EQ(ev(vm, u"var r = ('x'.q = 7); r"), std::string("7"));   // la valeur de l'affectation, pas celle du mutateur
}
