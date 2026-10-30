// LA BIBLIOTHÈQUE (phase B du J3) -- Array (tâche 12c) : le constructeur en C++,
// TOUT Array.prototype en JavaScript (l'amorce) avec ses chemins rapides denses,
// et la réabsorption d'une queue éparse dans la partie dense (Arr::put_index).
// N'inclut que harness.hpp et js_eval.hpp.
#include <cstdio>
#include <ctime>
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

namespace {
// Le tableau global `nom` (un Arr), ou nullptr.
Arr* tableau_global(Heap& h, Vm& vm, std::u16string_view nom) {
  const Property* p = vm.global()->find_own(h.intern(nom));
  if (p == nullptr || !p->value.is_object() || p->value.as_obj()->cell_kind() != CellKind::Arr) return nullptr;
  return static_cast<Arr*>(p->value.as_obj());
}
}  // namespace

TEST(web_js_array_constructor_and_is_array) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"new Array(3).length + ',' + Array(1, 2).length + ',' + Array('3').length + ',' + (0 in new Array(3))"),
           std::string("3,2,1,false"));
  CHECK_EQ(ev_err(vm, u"new Array(-1)").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"Array.isArray([]) + ',' + Array.isArray(Array.prototype) + ',' + Array.isArray({length: 0})"), std::string("true,true,false"));
  // LE LIEN CONSTRUCTEUR <-> PROTOTYPE (kLiensDeConstructeurs, 11b).
  CHECK_EQ(ev(vm, u"var p = Array.prototype; Array.prototype = 1; '' + (Array.prototype === p) + (p.constructor === Array)"
                  u" + (p === Object.getPrototypeOf([]))"), std::string("truetruetrue"));
  // ES5.1 §15.4.2.2 : un nombre non entier (ToUint32(n) != n) est une RangeError ;
  // un seul argument NON nombre est un élément.
  CHECK_EQ(ev_err(vm, u"Array(1.5)").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"var x = Array('a'); x.length + x[0] + Array(4294967295).length + Array().length"),
           std::string("1a42949672950"));
  CHECK_EQ(ev(vm, u"Array.length + ',' + Array.isArray.length + ',' + Array.prototype.push.length"), std::string("1,1,1"));
}

TEST(web_js_array_methods_follow_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2]; a.push(3, 4) + ',' + a.pop() + ',' + a.shift() + ',' + a.unshift(0) + ',' + a"), std::string("4,4,1,3,0,2,3"));
  CHECK_EQ(ev(vm, u"[1, 2, 3, 4].slice(1, -1) + '|' + [1, 2, 3].splice(1, 1, 'x', 'y') + '|' + [1].concat([2, [3]], 4).length"), std::string("2,3|2|4"));
  CHECK_EQ(ev(vm, u"[3, 1, 2].sort() + '|' + [10, 9, 1].sort() + '|' + [3, 1, 2].sort(function(a, b){ return b - a })"), std::string("1,2,3|1,10,9|3,2,1"));
  CHECK_EQ(ev(vm, u"var s = [1, void 0, , 0].sort(); s.length + ':' + s[0] + s[1] + (2 in s) + (3 in s)"), std::string("4:01truefalse"));
  CHECK_EQ(ev(vm, u"[null, void 0, 1].join() + '|' + [1, [2, 3]] + '|' + Array.prototype.join.call({length: 2, 0: 'a', 1: 'b'}, '-')"),
           std::string(",,1|1,2,3|a-b"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].indexOf(2) + ',' + [1, 2, 1].lastIndexOf(1) + ',' + [NaN].indexOf(NaN)"), std::string("1,2,-1"));
  CHECK_EQ(ev(vm, u"var r = [1, , 3].map(function(x){ return x * 2 }); r.length + ',' + (1 in r) + ',' + r[2]"), std::string("3,false,6"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].filter(function(x){ return x & 1 }) + '|' + [1, 2, 3].reduce(function(a, b){ return a + b })"), std::string("1,3|6"));
  CHECK_EQ(ev(vm, u"[].reduce(function(){})"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"var s = ''; [1, 2, 3].forEach(function(x, i, o){ s += x; if (i === 0) delete o[1] }); s"), std::string("13"));
  CHECK_EQ(ev(vm, u"[1, 2].every(function(x){ return x > 0 }) + ',' + [1, 2].some(function(x){ return x > 1 })"), std::string("true,true"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].reverse() + ''"), std::string("3,2,1"));
  CHECK_EQ(ev(vm, u"var o = {length: 1, 0: 'a'}; Array.prototype.push.call(o, 'b'); o.length + o[1]"), std::string("2b"));
}

// LES CHEMINS GÉNÉRIQUES (la norme pas à pas) sur des objets « array-like » et des
// tableaux creux : aucun chemin rapide ne les prend. Attendus = node v20.
TEST(web_js_array_generic_paths_on_array_likes_and_holes) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = {length: 3, 0: 'a', 2: 'c'}, P = Array.prototype;"
                  u" P.pop.call(o) + o.length + (2 in o) + '|' + P.shift.call(o) + o.length + (1 in o) + (0 in o)"),
           std::string("c2false|a1falsefalse"));
  CHECK_EQ(ev(vm, u"var o = {length: 2, 0: 'x', 1: 'y'}; Array.prototype.unshift.call(o, 'a', 'b') + ':' + o[0] + o[1] + o[2] + o[3]"),
           std::string("4:abxy"));
  CHECK_EQ(ev(vm, u"var o = {length: 3, 0: 1, 2: 3}; Array.prototype.reverse.call(o); o[0] + ',' + (1 in o) + ',' + o[2]"),
           std::string("3,false,1"));
  CHECK_EQ(ev(vm, u"var o = {length: 4, 0: 'a', 1: 'b', 2: 'c', 3: 'd'}; var r = Array.prototype.splice.call(o, 1, 2, 'X');"
                  u" r + '|' + o.length + o[0] + o[1] + o[2] + (3 in o)"),
           std::string("b,c|3aXdfalse"));
  CHECK_EQ(ev(vm, u"var o = {length: 2, 0: 'a', 1: 'b'}; Array.prototype.splice.call(o, 1, 0, 'X', 'Y'); o.length + o[0] + o[1] + o[2] + o[3]"),
           std::string("4aXYb"));
  CHECK_EQ(ev(vm, u"var a = [1, , 3, , 5]; a.reverse(); a.length + ':' + a[0] + (1 in a) + a[2] + (3 in a) + a[4]"),
           std::string("5:5false3false1"));
  CHECK_EQ(ev(vm, u"var a = [1, , 3]; a.shift() + ',' + a.length + ',' + (0 in a) + ',' + a[1]"), std::string("1,2,false,3"));
  CHECK_EQ(ev(vm, u"var a = [, 2]; a.unshift(0) + ',' + a[0] + ',' + (1 in a) + ',' + a[2]"), std::string("3,0,false,2"));
  CHECK_EQ(ev(vm, u"var r = [1, , 3].slice(0); r.length + ',' + (1 in r) + '|' + [ , ].concat([ , ]).length"), std::string("3,false|2"));
  CHECK_EQ(ev(vm, u"var a = [1, 2, 3, 4, 5]; a.splice(-2) + '|' + a + '|' + a.splice() + '|' + a"), std::string("4,5|1,2,3||1,2,3"));
  CHECK_EQ(ev(vm, u"[1, 2, 3, 2].lastIndexOf(2, -2) + ',' + [1, 2, 3].indexOf(3, -1) + ',' + [1, 2].indexOf(1, 5) + ',' + [1].lastIndexOf(1, -5)"),
           std::string("1,2,-1,-1"));
  CHECK_EQ(ev(vm, u"[1, 2, 3].reduceRight(function(a, b){ return a + '' + b }) + ',' + [[1], [2]].reduce(function(a, b){ return a.concat(b) }, [0])"),
           std::string("321,0,1,2"));
  CHECK_EQ(ev(vm, u"var t = {}; var r = ''; [1].forEach(function(){ r = this === t }, t); r"), std::string("true"));
  CHECK_EQ(ev(vm, u"Array.prototype.join.call('abc', '-') + '|' + Array.prototype.slice.call('abc', 1)"), std::string("a-b-c|b,c"));
  CHECK_EQ(ev(vm, u"[1, 'a', true, null].toLocaleString() + '|' + Array.prototype.toString.call({join: 7})"),
           std::string("1,a,true,|[object Object]"));
  CHECK_EQ(ev(vm, u"[].map(1)"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"[1, 2].sort(1)"), std::string("THROW"));
  // concat : un argument non tableau est UN élément, même s'il a une `length`.
  CHECK_EQ(ev(vm, u"var c = [1].concat({length: 2, 0: 'x'}, 'ab'); c.length + typeof c[1] + c[2]"), std::string("3objectab"));
}

// UN TRI STABLE (le mutant `<= 0` au lieu de `< 0` permute les égaux), et sa
// comparaison qui rend NaN vaut 0.
TEST(web_js_array_sort_is_stable) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"[{k: 1, i: 0}, {k: 1, i: 1}].sort(function(x, y){ return x.k - y.k })"
                  u".map(function(o){ return o.i }).join('')"), std::string("01"));
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 40; i++) a.push({k: i % 3, i: i});"
                  u" a.sort(function(x, y){ return x.k - y.k }); var ok = true;"
                  u" for (i = 1; i < 40; i++) if (a[i - 1].k === a[i].k && a[i - 1].i > a[i].i) ok = false; ok"), std::string("true"));
  CHECK_EQ(ev(vm, u"[3, 1, 2].sort(function(){ return NaN }) + ''"), std::string("3,1,2"));
}

// REVIEW FOCUS N° 2 : gelé -> TypeError sans rien écrire ; un mutateur d'indice
// HÉRITÉ est appelé ; un accesseur PROPRE est lu. Le chemin rapide ne les prend pas.
TEST(web_js_array_push_on_a_frozen_or_accessor_array_takes_the_generic_path) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2]; Object.freeze(a); var r = false; try { a.push(3) } catch (e) { r = e instanceof TypeError } '' + r + a.length"),
           std::string("true2"));
  CHECK_EQ(ev(vm, u"var log = ''; Object.defineProperty(Array.prototype, '2', { set: function(v){ log += 's' + v }, configurable: true });"
                  u" var b = [0, 1]; var n = b.push(9); delete Array.prototype[2]; log + n + b.length + (2 in b)"), std::string("s933false"));
  CHECK_EQ(ev(vm, u"var c = [0, 1, 2, 3]; Object.defineProperty(c, 1, { get: function(){ return 'g' }, configurable: true });"
                  u" c.pop() + ',' + c.length + ',' + c[1] + ',' + c.indexOf('g')"), std::string("3,3,g,1"));
  // Une `length` NON INSCRIPTIBLE sans gel (extensible, indices ordinaires) : le
  // chemin rapide l'exige aussi -- TypeError (§15.4.5.1 4.b, Throw = true), rien d'écrit.
  CHECK_EQ(ev(vm, u"var d = [1]; Object.defineProperty(d, 'length', {writable: false}); var r = false;"
                  u" try { d.push(2) } catch (e) { r = e instanceof TypeError } '' + r + d.length + (1 in d)"), std::string("true1false"));
  // NON EXTENSIBLE seulement : le nouvel indice est refusé (TypeError) ; pop, qui
  // n'ajoute rien, passe.
  CHECK_EQ(ev(vm, u"var e = [1, 2]; Object.preventExtensions(e); var r = false; try { e.push(3) } catch (x) { r = x instanceof TypeError }"
                  u" '' + r + e.length + e.pop() + e.length"), std::string("true221"));
  // Scellé : pop SUPPRIME un indice non configurable -> TypeError ([[Delete]] avec Throw).
  CHECK_EQ(ev(vm, u"var f = [1, 2]; Object.seal(f); var r = false; try { f.pop() } catch (x) { r = x instanceof TypeError } '' + r + f.length"),
           std::string("true2"));
}

// L'AMORCE NE PASSE JAMAIS PAR Array.prototype : ses listes internes (le tri, les
// morceaux de join, les résultats) s'écrivent par %DenseAppend / %CreateDataIndex,
// et elle ne lit que des indices présents. Un mutateur et un accesseur posés sur
// Array.prototype[0] et [1] ne sont jamais appelés.
TEST(web_js_array_an_index_accessor_on_array_prototype_does_not_hijack_the_bootstrap) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var log = '';"
                  u" Object.defineProperty(Array.prototype, '0', { get: function(){ log += 'g'; return 'G' }, set: function(){ log += 's' }, configurable: true });"
                  u" Object.defineProperty(Array.prototype, '1', { get: function(){ log += 'g'; return 'G' }, set: function(){ log += 's' }, configurable: true });"
                  u" var r = [[3, 1, 2].sort() + '', [5, 4].join('-'), [1, 2].map(function(x){ return x + 1 }) + '',"
                  u"   [1, 2, 3].filter(function(x){ return x > 1 }) + '', [7].concat([8]) + '', [1, 2, 3].slice(1) + '',"
                  u"   [1, 2, 3].splice(0, 2) + '', [[2], [1]].sort(function(a, b){ return a[0] - b[0] }) + '',"
                  u"   'a-b'.split('-') + '', 'xyx'.replace(/x/g, 'z'), 'abc'.match(/b/)[0],"
                  u"   Object.keys({a: 1, b: 2}) + '', Math.max.apply(null, [4, 9])].join('|');"
                  u" delete Array.prototype[0]; delete Array.prototype[1]; r + '|' + log"),
           std::string("1,2,3|5-4|2,3|2,3|7,8|2,3|1,2|1,2|a,b|zyz|b|a,b|9|"));
}

TEST(web_js_array_join_is_linear) {
  Heap h;
  Vm vm(h);
  // Le tableau de 100 000 cases est fait par split (natif) et non par une boucle
  // `a[i] = 'x'` : en Debug ASan, cette boucle seule coûte ~11 s (90 µs le tour,
  // BASE 030fe95 identique) -- le cas dépasserait les 15 s. Le join, lui, est le même.
  CHECK_EQ(ev(vm, u"var s = 'x'; while (s.length < 100000) s += s; var a = s.slice(0, 100000).split('');"
                  u" a.length + ',' + a.join('').length"), std::string("100000,100000"));
  CHECK_EQ(ev(vm, u"var b = []; for (var i = 0; i < 20000; i++) b[i] = { toString: function(){ return 'y' } }; b.join('').length"),
           std::string("20000"));
}

// join lit `length` (étape 2) AVANT ToString(separator) (étape 4) : un séparateur
// qui allonge le tableau ne change pas le nombre d'éléments joints (node : "1-2").
// Le chemin rapide doit recevoir `len` -- sans lui, "1-2-3".
TEST(web_js_array_join_and_index_of_keep_the_length_read_first) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = [1, 2]; a.join({ toString: function(){ a.push(3); return '-' } })"), std::string("1-2"));
  CHECK_EQ(ev(vm, u"var b = [1, 2]; b.indexOf(3, { valueOf: function(){ b.push(3); return 0 } })"), std::string("-1"));
  CHECK_EQ(ev(vm, u"var c = [1, 2, 3]; c.splice({ valueOf: function(){ c.push(4); return 1 } }, 1) + '|' + c"), std::string("2|1,3"));
  CHECK_EQ(ev(vm, u"var d = [1, 2]; d.lastIndexOf(1, { valueOf: function(){ d.length = 0; return 1 } })"), std::string("-1"));
}

// LE CHEMIN RAPIDE D'unshift, splice, shift, slice sur un grand tableau dense : le
// résultat est celui de la norme, et la longueur suit.
TEST(web_js_array_dense_fast_paths_agree_with_the_generic_algorithm) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 1000; i++) a.push(i);"
                  u" a.unshift(-2, -1); a.splice(500, 10, 'x'); var s = a.shift(); a.reverse();"
                  u" s + ',' + a.length + ',' + a[0] + ',' + a[a.length - 1] + ',' + a.indexOf('x') + ',' + a.slice(490, 492)"),
           std::string("-2,992,999,-1,492,509,508"));
  CHECK_EQ(ev(vm, u"var b = [1, 2, 3]; var p = b.pop(); var q = [].pop(); var t = [].shift(); p + ',' + q + ',' + t + ',' + b"),
           std::string("3,undefined,undefined,1,2"));
}

TEST(web_js_array_a_sparse_tail_is_reabsorbed_into_the_dense_part) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var a = []; a[2] = 'c'; a[1] = 'b'; a[0] = 'a'; a.length") == "3");
  Obj* g = vm.global();
  const Property* p = g->find_own(h.intern(u"a"));
  REQUIRE(p != nullptr && p->value.as_obj()->cell_kind() == CellKind::Arr);
  CHECK_EQ(static_cast<Arr*>(p->value.as_obj())->dense().size(), size_t{3});
  // Un ACCESSEUR (ou une donnée non ordinaire) dans la queue arrête la reprise : la
  // partie dense s'arrête juste avant, l'accesseur reste une propriété.
  REQUIRE(ev(vm, u"var b = []; b[3] = 'd'; Object.defineProperty(b, 2, {get: function(){ return 'G' }, configurable: true, enumerable: true});"
                 u" b[1] = 'b'; b[0] = 'a'; b.join('')") == "abGd");
  Arr* b = tableau_global(h, vm, u"b");
  REQUIRE(b != nullptr);
  CHECK_EQ(b->dense().size(), size_t{2});
  // Un tableau rempli À REBOURS : la reprise est linéaire (une passe, un reindex).
  CHECK_EQ(ev(vm, u"var c = []; for (var i = 30000; i >= 0; i--) c[i] = i; c.length + ',' + c[15000]"), std::string("30001,15000"));
  Arr* c = tableau_global(h, vm, u"c");
  REQUIRE(c != nullptr);
  CHECK_EQ(c->dense().size(), size_t{30001});
  CHECK_EQ(c->own_count(), size_t{0});
}

namespace {
double cpu_s() {
  timespec t;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
  return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e9;
}
#ifdef NDEBUG
constexpr int kNRemplissage = 20000;
constexpr double kPlafondRemplissage = 2.0;   // s CPU : BASE 0,06-0,08 s, la reprise quadratique 3-10 s
#else
constexpr int kNRemplissage = 4000;
constexpr double kPlafondRemplissage = 6.0;   // s CPU, Debug ASan (mesures au rapport, ronde 1)
#endif
}  // namespace

// RONDE 1 (I1) : LA RÉABSORPTION NE REND PAS QUADRATIQUE UN REMPLISSAGE CROISSANT.
// (1) des clés d'indice HAUTES, puis un remplissage depuis 0 : rien n'est adjacent,
// rien n'est repris -- chaque ajout est O(1) ; (2) les pairs puis les impairs :
// chaque impair n'a qu'UNE clé adjacente (le pair suivant), sur N/2 -- reprendre
// coûterait un effacement et un reindex de tout props_ à chaque ajout. Temps CPU
// borné, marge large ; la reprise naïve de 073b588 les dépassait (×100 sur BASE).
TEST(web_js_array_an_ascending_fill_around_sparse_keys_stays_linear) {
  Heap h;
  Vm vm(h);
  const std::string n8 = std::to_string(kNRemplissage);
  const std::u16string n(n8.begin(), n8.end());
  double t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var N = " + n + u"; var a = []; for (var i = 0; i < N; i++) a[10 * N + i] = 1;"
                  u" for (var j = 0; j < N; j++) a[j] = 1; a.length === 11 * N"), std::string("true"));
  const double haut = cpu_s() - t0;
  t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var b = []; for (var i = 0; i < 2 * N; i += 2) b[i] = 1; for (var j = 1; j < 2 * N; j += 2) b[j] = 1;"
                  u" var ok = b.length === 2 * N; for (j = 0; j < 2 * N; j++) if (b[j] !== 1) ok = false; ok"),
           std::string("true"));
  const double alterne = cpu_s() - t0;
  std::printf("    remplissage N=%d : clés hautes %.3f s, pairs puis impairs %.3f s (plafond %.1f s)\n", kNRemplissage, haut,
              alterne, kPlafondRemplissage);
  CHECK(haut < kPlafondRemplissage);
  CHECK(alterne < kPlafondRemplissage);
}

namespace {
#ifdef NDEBUG
constexpr int kNTrou = 8000;
constexpr double kPlafondTrou = 2.0;   // s CPU : BASE 0,26 + 0,60 s, la reprise répétée de 803813b 10 + 17 s
#else
constexpr int kNTrou = 1500;
constexpr double kPlafondTrou = 4.0;   // s CPU, Debug ASan (mesures au rapport, ronde 2)
#endif
}  // namespace

// RONDE 2 (N1) : UN TROU QU'ON REBOUCHE EN BOUCLE ne fait pas osciller la queue
// entre la partie dense et les propriétés. Chaque `delete` au milieu dé-spécialise
// la queue (une clé allouée par case) ; la reprise à la réécriture la ramenait,
// et le tour suivant recommençait -- 30 à 40 fois BASE. Au milieu, puis en tête.
TEST(web_js_array_refilling_a_hole_in_a_loop_does_not_churn_the_tail) {
  Heap h;
  Vm vm(h);
  const std::string n8 = std::to_string(kNTrou);
  const std::u16string n(n8.begin(), n8.end());
  double t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var N = " + n + u", a = []; for (var i = 0; i < N; i++) a[i] = i;"
                  u" for (var r = 0; r < N; r++) { delete a[N / 2]; a[N / 2] = r }"
                  u" a.length + ',' + a[N / 2] + ',' + a[N - 1] + ',' + Object.keys(a).length"),
           n8 + "," + std::to_string(kNTrou - 1) + "," + std::to_string(kNTrou - 1) + "," + n8);
  const double milieu = cpu_s() - t0;
  t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var b = []; for (var i = 0; i < N; i++) b[i] = i;"
                  u" for (var r = 0; r < N; r++) { delete b[0]; b[0] = r } b[0] + ',' + b[N - 1] + ',' + b.lastIndexOf(N - 1)"),
           std::to_string(kNTrou - 1) + "," + std::to_string(kNTrou - 1) + "," + std::to_string(kNTrou - 1));
  const double tete = cpu_s() - t0;
  // Rempli À REBOURS (ronde 4) : N écritures éparses donnent 4N de crédit, que les
  // reprises CONSOMMENT -- quelques oscillations, puis plus rien.
  t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var c = []; for (var i = N - 1; i >= 0; i--) c[i] = i;"
                  u" for (var r = 0; r < N; r++) { delete c[N / 2]; c[N / 2] = r } c[N / 2] + ',' + c[N - 1] + ',' + c.length"),
           std::to_string(kNTrou - 1) + "," + std::to_string(kNTrou - 1) + "," + n8);
  const double rebours = cpu_s() - t0;
  // Vidé par `length = 0`, puis rempli à rebours : chaque écriture éparse crédite
  // la reprise (ronde 4), et le tableau se reprend en entier.
  REQUIRE(ev(vm, u"b.length = 0; for (var i = 300; i >= 0; i--) b[i] = i; b.length") == "301");
  {
    const Property* p = vm.global()->find_own(h.intern(u"b"));
    REQUIRE(p != nullptr && p->value.as_obj()->cell_kind() == CellKind::Arr);
    CHECK_EQ(static_cast<Arr*>(p->value.as_obj())->dense().size(), size_t{301});
  }
  std::printf("    trou rebouché N=%d : au milieu %.3f s, en tête %.3f s, rempli à rebours %.3f s (plafond %.1f s)\n", kNTrou,
              milieu, tete, rebours, kPlafondTrou);
  CHECK(milieu < kPlafondTrou);
  CHECK(tete < kPlafondTrou);
  CHECK(rebours < kPlafondTrou);
}

namespace {
#ifdef NDEBUG
constexpr int kNPush = 100000, kNShift = 200;
constexpr double kPlafondRemue = 2.0;   // s CPU : b7e90b9 (drapeau définitif) ~1,7 s de push + des secondes de shift génériques
#else
constexpr int kNPush = 5000, kNShift = 50;
constexpr double kPlafondRemue = 6.0;   // s CPU, Debug ASan (mesures au rapport, ronde 3)
#endif
// La file : 0..99, puis 0..kNPush-1 ; kNShift retraits en tête.
std::string attendu_file() {
  long somme = 0;
  for (int r = 0; r < kNShift; ++r) somme += r < 100 ? r : r - 100;
  const int tete = kNShift < 100 ? kNShift : kNShift - 100;
  return std::to_string(100 + kNPush - kNShift) + "," + std::to_string(somme) + "," + std::to_string(tete);
}
}  // namespace

// RONDES 3 ET 4 : UN TABLEAU REMUÉ UNE FOIS (un trou rebouché) RETROUVE SA PARTIE
// DENSE ET LES CHEMINS RAPIDES (b7e90b9 le gardait épars pour toujours : push ×4,
// shift ×390). Ronde 4 : le trou rebouché n'a pas de crédit, mais les `push` qui
// suivent sont des écritures éparses qui créditent ; la queue est reprise après
// environ p/3 ajouts. Une file : push puis shift.
TEST(web_js_array_an_array_stirred_once_regains_its_fast_paths) {
  Heap h;
  Vm vm(h);
  const std::string p8 = std::to_string(kNPush), s8 = std::to_string(kNShift);
  const std::u16string np(p8.begin(), p8.end()), ns(s8.begin(), s8.end());
  const double t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 100; i++) a.push(i); delete a[5]; a[5] = 5;"
                  u" for (i = 0; i < " + np + u"; i++) a.push(i); var s = 0; for (var r = 0; r < " + ns + u"; r++) s += a.shift();"
                  u" a.length + ',' + s + ',' + a[0]"),
           attendu_file());
  const double t = cpu_s() - t0;
  std::printf("    remué une fois puis %d push et %d shift : %.3f s (plafond %.1f s)\n", kNPush, kNShift, t, kPlafondRemue);
  CHECK(t < kPlafondRemue);
  Arr* a = tableau_global(h, vm, u"a");
  REQUIRE(a != nullptr);
  CHECK_EQ(a->dense().size(), static_cast<size_t>(a->length()));
}

namespace {
#ifdef NDEBUG
constexpr int kNDecale = 4000, kToursDecale = 200;
constexpr double kPlafondDecale = 1.0;   // s CPU par méthode : 79821f0 2,3-2,8 s, cff86cd 0,01 s (rapport, ronde 4)
#else
constexpr int kNDecale = 1000, kToursDecale = 100;
constexpr double kPlafondDecale = 3.0;   // s CPU par méthode, Debug ASan (mesures au rapport, ronde 4)
#endif
}  // namespace

// RONDE 4 : UN TABLEAU REMUÉ UNE FOIS PUIS SEULEMENT DÉCALÉ (`shift`, `unshift`,
// `splice`, sans aucun `push`) retrouve aussi sa partie dense : le premier appel
// générique RÉÉCRIT les clés éparses, et ces réécritures créditent la reprise.
// Sans elles, chaque appel restait générique, en O(n) (re-revue 2 : ×300 à ×400).
TEST(web_js_array_a_stirred_array_regains_its_fast_paths_by_shifting) {
  Heap h;
  Vm vm(h);
  const std::string n8 = std::to_string(kNDecale), t8 = std::to_string(kToursDecale);
  const std::u16string n(n8.begin(), n8.end()), tours(t8.begin(), t8.end());
  struct Methode {
    const char16_t* appel;
    std::string attendu;   // length + ',' + a[0]
  };
  const Methode methodes[] = {
      {u"a.shift()", std::to_string(kNDecale - kToursDecale) + "," + t8},
      {u"a.unshift(r)", std::to_string(kNDecale + kToursDecale) + "," + std::to_string(kToursDecale - 1)},
      {u"a.splice(10, 1, r, r)", std::to_string(kNDecale + kToursDecale) + ",0"},
  };
  for (const Methode& m : methodes) {
    const double t0 = cpu_s();
    CHECK_EQ(ev(vm, u"var N = " + n + u", a = []; for (var i = 0; i < N; i++) a[i] = i; delete a[N / 2]; a[N / 2] = N / 2;"
                    u" for (var r = 0; r < " + tours + u"; r++) " + std::u16string(m.appel) + u"; a.length + ',' + a[0]"),
             m.attendu);
    const double t = cpu_s() - t0;
    std::printf("    remué une fois puis %d appels : %.3f s (plafond %.1f s)\n", kToursDecale, t, kPlafondDecale);
    CHECK(t < kPlafondDecale);
    Arr* a = tableau_global(h, vm, u"a");
    REQUIRE(a != nullptr);
    CHECK_EQ(a->dense().size(), static_cast<size_t>(a->length()));
  }
}

// RONDE 4 : UNE QUEUE RÉÉCRITE PAR DES ÉCRITURES ÉPARSES PAIE SA PROPRE REPRISE. Un
// trou rebouché sans crédit laisse la queue éparse (aucune écriture éparse ne l'a
// payée) ; ses clés supprimées puis réécrites à rebours créditent assez pour que
// l'ajout en fin dense les reprenne. (Ronde 3 : le même scénario exerçait la remise
// à zéro du compteur, qui n'existe plus.)
TEST(web_js_array_sparse_writes_pay_for_the_reprise_of_their_tail) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var a = []; for (var i = 0; i < 10; i++) a[i] = i; for (var r = 0; r < 6; r++) { delete a[5]; a[5] = r }"
                 u" a.length") == "10");
  Arr* a = tableau_global(h, vm, u"a");
  REQUIRE(a != nullptr);
  CHECK_EQ(a->dense().size(), size_t{6});   // sans crédit : 6..9 restent éparses
  REQUIRE(ev(vm, u"delete a[6]; delete a[7]; delete a[8]; delete a[9]; a[9] = 9; a[8] = 8; a[7] = 7; a[6] = 6; a.join('')") ==
          "0123456789");
  CHECK_EQ(a->dense().size(), size_t{10});
  CHECK(!a->has_index_keys());
}

namespace {
#ifdef NDEBUG
constexpr int kNRemise = 8000;
constexpr double kPlafondRemise = 5.0;   // s CPU par boucle : BASE 0,8-1,8 s, cff86cd 8,2-9,5 s (rapport, ronde 4)
constexpr int kRDeclare = 4000, kToursDeclare = 20000;
constexpr double kPlafondDeclare = 2.0;   // s CPU : BASE 6,5 s, cff86cd 4,4 s
#else
constexpr int kNRemise = 1000;
constexpr double kPlafondRemise = 4.0;   // s CPU par boucle, Debug ASan (mesures au rapport, ronde 4)
constexpr int kRDeclare = 1000, kToursDeclare = 5000;
constexpr double kPlafondDeclare = 4.0;
#endif
}  // namespace

// RONDE 4 (re-revue 3) : UNE OPÉRATION BON MARCHÉ NE ROUVRE PAS L'OSCILLATION. Le
// compteur de la ronde 3 retombait dès qu'aucune clé d'indice ne restait -- un
// `pop`, une clé éparse jetable ou `a.length = N` juste après une reprise totale --
// et N1 oscillait de nouveau sans fin (×4 à ×14 BASE). Le crédit n'a pas de remise.
TEST(web_js_array_a_cheap_reset_does_not_reopen_the_churn) {
  Heap h;
  Vm vm(h);
  const std::string n8 = std::to_string(kNRemise);
  const std::u16string n(n8.begin(), n8.end());
  struct Boucle {
    const char16_t* fin;
    int longueur;   // la `length` finale
  };
  const Boucle boucles[] = {{u"a.push(0); a.pop()", kNRemise}, {u"a[N + 5] = 1; delete a[N + 5]", kNRemise + 6},
                            {u"a[N] = 1; a.length = N", kNRemise}};
  for (const Boucle& b : boucles) {
    const double t0 = cpu_s();
    CHECK_EQ(ev(vm, u"var N = " + n + u", a = []; for (var i = 0; i < N; i++) a[i] = i;"
                    u" for (var r = 0; r < N; r++) { delete a[N / 2]; a[N / 2] = r; " + std::u16string(b.fin) + u" }"
                    u" a.length + ',' + a[N / 2] + ',' + a[N - 1] + ',' + a.lastIndexOf(N - 1)"),
             std::to_string(b.longueur) + "," + std::to_string(kNRemise - 1) + "," + std::to_string(kNRemise - 1) + "," +
                 std::to_string(kNRemise - 1));
    const double t = cpu_s() - t0;
    std::printf("    N1 + remise bon marché N=%d : %.3f s (plafond %.1f s)\n", kNRemise, t, kPlafondRemise);
    CHECK(t < kPlafondRemise);
  }
}

// RONDE 4 : LA MESURE SE PAIE. Une suite trop courte (sous p/4) était re-mesurée à
// chaque ajout en tête, en O(R) par tour (le cas déclaré des rondes 1 à 3, deux fois
// plus rapide que BASE, mais linéaire par tour) : chaque clé trouvée consomme une
// unité de crédit, et le crédit épuisé, l'ajout ne mesure plus rien.
TEST(web_js_array_a_refused_measure_spends_its_credit) {
  Heap h;
  Vm vm(h);
  const std::string r8 = std::to_string(kRDeclare), t8 = std::to_string(kToursDeclare);
  const std::u16string r(r8.begin(), r8.end()), tours(t8.begin(), t8.end());
  const double t0 = cpu_s();
  CHECK_EQ(ev(vm, u"var R = " + r + u", a = []; for (var i = 1; i <= R; i++) a[i] = i; for (i = 0; i < 4 * R; i++) a[10 * R + i] = 1;"
                  u" for (var k = 0; k < " + tours + u"; k++) { a[0] = k; delete a[0] }"
                  u" a.length + ',' + (0 in a) + ',' + a[R] + ',' + a[10 * R]"),
           std::to_string(14 * kRDeclare) + ",false," + r8 + ",1");
  const double t = cpu_s() - t0;
  std::printf("    suite courte R=%d, %d tours : %.3f s (plafond %.1f s)\n", kRDeclare, kToursDeclare, t, kPlafondDeclare);
  CHECK(t < kPlafondDeclare);
}

// m2 (revue de 12b) : `has_index_keys` REDESCEND quand plus aucune clé d'indice ne
// reste (`length = 0` après un `delete` au milieu, ou la reprise de toute la queue)
// -- le chemin rapide d'ajout revient. Une clé d'indice qui RESTE (non configurable,
// au-delà de la troncature arrêtée) le garde levé.
TEST(web_js_array_index_keys_flag_drops_when_no_index_key_remains) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var a = [1, 2, 3]; delete a[1]; a.length = 0; a.push(7); a.push(8); a.length") == "2");
  Arr* a = tableau_global(h, vm, u"a");
  REQUIRE(a != nullptr);
  CHECK(!a->has_index_keys());
  CHECK_EQ(a->dense().size(), size_t{2});
  REQUIRE(ev(vm, u"var b = []; b[1] = 'y'; b[0] = 'x'; b.length") == "2");
  Arr* b = tableau_global(h, vm, u"b");
  REQUIRE(b != nullptr);
  CHECK(!b->has_index_keys());
  // Ce qui RESTE garde le drapeau, et son mutateur est toujours appelé.
  REQUIRE(ev(vm, u"var log = ''; var c = [0, 1, 2]; Object.defineProperty(c, 1, {set: function(v){ log += v }, get: function(){ return 'g' }, configurable: false});"
                 u" c.length = 0; c.length + ',' + c[1]") == "2,g");
  Arr* c = tableau_global(h, vm, u"c");
  REQUIRE(c != nullptr);
  CHECK(c->has_index_keys());
  CHECK_EQ(ev(vm, u"c[1] = 'z'; c.push(5); log + c.length + c[2]"), std::string("z35"));
}

// m3 (revue de 12b) : defineProperty d'une case DENSE dont le résultat est une case
// ordinaire {W, E, C} n'en sort pas la queue de la partie dense.
TEST(web_js_array_define_property_of_an_ordinary_dense_cell_stays_dense) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var a = [1, 2, 3, 4]; Object.defineProperty(a, 1, {value: 'v'});"
                 u" Object.defineProperty(a, 2, {value: 'w', writable: true, enumerable: true, configurable: true}); a.join('')") == "1vw4");
  Arr* a = tableau_global(h, vm, u"a");
  REQUIRE(a != nullptr);
  CHECK_EQ(a->dense().size(), size_t{4});
  CHECK(!a->has_index_keys());
  // Une case qui CHANGE d'attributs sort, avec sa queue (12b) : la norme est tenue.
  CHECK_EQ(ev(vm, u"Object.defineProperty(a, 1, {writable: false}); a[1] = 'x';"
                  u" a[1] + Object.getOwnPropertyDescriptor(a, 1).writable + Object.getOwnPropertyDescriptor(a, 2).writable"),
           std::string("vfalsetrue"));
}

TEST(web_js_array_methods_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'ÉCART, jamais un seuil absolu : l'amorce collecte déjà dans le constructeur.
  // 12 éléments et non 30 (le brief) : sous la torture, en Debug ASan, 30 coûtaient
  // 29 s ; 12 traversent les mêmes chemins (push dense, tri fusion sur trois largeurs,
  // map, slice, join).
  const size_t avant = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var a = []; for (var i = 0; i < 12; i++) a.push({ v: [12 - i] });"
                  u" a.sort(function(x, y){ return x.v[0] - y.v[0] }).map(function(o){ return o.v[0] }).slice(0, 3).join('-')"),
           std::string("1-2-3"));
  CHECK(h.collections_for_tests() > avant + 100);
}
