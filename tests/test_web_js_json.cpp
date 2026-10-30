// LA BIBLIOTHÈQUE (phase B du J3) -- JSON (tâche 13) : %JsonParse (la grammaire
// stricte de §15.12.1, ITÉRATIVE) et %JsonQuote en C++, le réviseur (Walk) et
// toute la sérialisation (§15.12.3) en JavaScript, l'amorce.
// N'inclut que harness.hpp et js_eval.hpp.
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

TEST(web_js_json_parse_is_strict_and_iterative) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = JSON.parse('{\"a\": [1, 2.5e1, true, null, \"\\\\u00e9\"]}'); o.a[1] + o.a[4] + o.a.length"), std::string("25é5"));
  CHECK_EQ(ev(vm, u"JSON.parse('[1,]')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse(\"{'a': 1}\")"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse('NaN')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse('\"\\\\x41\"')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"JSON.parse(' 7 ')"), std::string("7"));
  CHECK_EQ(ev(vm, u"JSON.parse('{\"a\":1,\"a\":2}').a"), std::string("2"));
  CHECK_EQ(ev(vm, u"JSON.parse('[1,[2]]', function(k, v){ return typeof v === 'number' ? v * 10 : v })[1][0]"), std::string("20"));
}

// La grammaire, au-delà du brief : chaque refus est une SyntaxError NOMMÉE.
TEST(web_js_json_parse_refuses_what_es51_refuses) {
  Heap h;
  Vm vm(h);
  const char16_t* const refuses[] = {
      u"''", u"'{\"a\":1,}'", u"'01'", u"'1.'", u"'.5'", u"'+1'", u"'-'", u"'1e'", u"'Infinity'", u"'tru'",
      u"'nul'", u"'[1 2]'", u"'{\"a\" 1}'", u"'{a: 1}'", u"'\"a'", u"'\"\\t\"'", u"'\"\\\\v\"'", u"'\"\\\\u12\"'",
      u"'1 2'", u"'\\u00a07'", u"'/* */1'", u"'[1]]'", u"'{}}'", u"'\"\\\\0\"'", u"'\\v1'",
  };
  for (const char16_t* r : refuses) {
    const std::string e = ev_err(vm, u"JSON.parse(" + std::u16string(r) + u")");
    CHECK_EQ(e.rfind("SyntaxError", 0), 0u);
  }
  // `undefined` devient "undefined" (ToString) : refusé aussi.
  CHECK_EQ(ev_err(vm, u"JSON.parse()").rfind("SyntaxError", 0), 0u);
}

TEST(web_js_json_parse_reads_every_production) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var x = JSON.parse('\\t\\r\\n [ -0 , 0.5, 1E2, 1e-2, -12.5e+1, \"\\\\\"\\\\\\\\\\\\/\\\\b\\\\f\\\\n\\\\r\\\\t\", {} , [ ] ] ');"
                  u" (1 / x[0]) + ',' + x[1] + ',' + x[2] + ',' + x[3] + ',' + x[4] + ',' + x[5].length + ',' + typeof x[6] + ',' + x[7].length"),
           std::string("-Infinity,0.5,100,0.01,-125,8,object,0"));
  CHECK_EQ(ev(vm, u"var s = JSON.parse('\"\\\\ud83d\\\\ude00\\\\u0041\"'); s.length + ',' + s.charCodeAt(0) + ',' + s.charAt(2)"),
           std::string("3,55357,A"));
  CHECK_EQ(ev(vm, u"JSON.parse('true') + ',' + JSON.parse('false') + ',' + JSON.parse('null') + ',' + JSON.parse('\"\"').length"),
           std::string("true,false,null,0"));
  // Une clé `__proto__` est une propriété ORDINAIRE (§20.3) ; les clés en double :
  // la dernière valeur, à la place de la première.
  CHECK_EQ(ev(vm, u"var o = JSON.parse('{\"__proto__\": 1, \"b\": 2, \"a\": 3, \"b\": 4}');"
                  u" o.__proto__ + ',' + (Object.getPrototypeOf(o) === Object.prototype) + ',' + Object.keys(o) + ',' + o.b"),
           std::string("1,true,__proto__,b,a,4"));
  CHECK_EQ(ev(vm, u"var a = JSON.parse('[1, 2, 3]'); Array.isArray(a) + ',' + a.length + ',' + (Object.getPrototypeOf(a) === Array.prototype)"),
           std::string("true,3,true"));
  CHECK_EQ(ev(vm, u"JSON.parse.length + ',' + JSON.stringify.length + ',' + Object.prototype.toString.call(JSON)"),
           std::string("2,3,[object JSON]"));
}

// REVIEW FOCUS N° 3 (premier volet) : 100 000 `[` -> SyntaxError NOMMÉE, jamais
// un SIGSEGV -- y compris sous ASan Debug.
TEST(web_js_json_parse_of_100000_open_brackets_is_a_named_syntax_error) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = '['; while (s.length < 100000) s += s; s.length >= 100000") == "true");
  const std::string e = ev_err(vm, u"JSON.parse(s)");
  CHECK_EQ(e.rfind("SyntaxError", 0), 0u);
  CHECK(e.find("256") != std::string::npos);   // la borne est NOMMÉE (kMaxNestingDepth)
}

// La borne EXACTE : 256 niveaux passent (et le réviseur les marche), 257 non.
TEST(web_js_json_parse_accepts_exactly_the_nesting_bound) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var o = '', f = ''; for (var i = 0; i < 256; i++) { o += '['; f += ']' }"
                  u" var r = JSON.parse(o + f, function(k, v){ return v }), n = 0; while (Array.isArray(r)) { r = r[0]; n++ } n"),
           std::string("256"));
  CHECK_EQ(ev_err(vm, u"JSON.parse('[' + o + f + ']')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"var p = ''; for (var i = 0; i < 257; i++) p += '{\"a\":'; JSON.parse(p)").rfind("SyntaxError", 0), 0u);
}

// §15.12.2 Walk : la marche en profondeur d'abord, `this` le porteur, undefined SUPPRIME.
TEST(web_js_json_parse_walks_the_reviver_as_es51_says) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var vus = []; JSON.parse('{\"a\": [1, {\"b\": 2}], \"c\": 3}', function(k, v){ vus.push(k); return v }); vus.join('|')"),
           std::string("0|b|1|a|c|"));
  CHECK_EQ(ev(vm, u"var r = JSON.parse('{\"a\": 1, \"b\": 2}', function(k, v){ return k === 'a' ? void 0 : v });"
                  u" Object.keys(r).join()"),
           std::string("b"));
  CHECK_EQ(ev(vm, u"var t = []; JSON.parse('[5]', function(k, v){ t.push(Array.isArray(this) ? 'A' : typeof this[''] ); return v }); t.join()"),
           std::string("A,object"));
  // Un refus de [[DefineOwnProperty]] est SILENCIEUX (Throw = false) : le réviseur a gelé le porteur.
  CHECK_EQ(ev(vm, u"JSON.parse('{\"a\": 1, \"b\": 2}', function(k, v){ if (k === 'a') Object.freeze(this); return k === '' ? v : 9 }).b"),
           std::string("2"));
  // Le [[Delete]](P, false) aussi : le réviseur gèle le porteur puis rend undefined.
  CHECK_EQ(ev(vm, u"var g = JSON.parse('{\"a\": 1, \"b\": 2}', function(k, v){ if (k === 'a') Object.freeze(this); return k === '' ? v : void 0 });"
                  u" g.a + ',' + g.b + ',' + Object.isFrozen(g)"),
           std::string("1,2,true"));
  // m4 de la revue : un réviseur qui GREFFE un cycle sur un frère pas encore marché --
  // la borne effective est la pile de la machine, une RangeError nommée.
  CHECK_EQ(ev_err(vm, u"JSON.parse('{\"a\": 1, \"b\": {}}', function(k, v){ if (k === 'a') this.b.c = this; return v })")
               .rfind("RangeError", 0), 0u);
}

// m2 de la revue (ronde 1) : %DefineOwn(…, jeter = false) rend `false` sur le SEUL
// rejet de §8.12.9 / §15.4.5.1 ; toute autre erreur lève. Appelée en direct : depuis
// une page, Walk n'atteint aucune autre erreur (ses clés sont des indices ou des
// clés ordinaires ; « trop de propriétés » est derrière le plafond du tas).
TEST(web_js_json_define_own_without_throw_rejects_quietly_and_lets_the_rest_out) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var g = Object.freeze({a: 1}), t = [1, 2]; 0") == "0");
  const Value g = vm.global()->find_own(h.intern(u"g"))->value;
  const Value t = vm.global()->find_own(h.intern(u"t"))->value;
  Str* a = h.new_string(u"a");
  Str* z = h.new_string(u"z");
  Str* longueur = h.new_string(u"length");
  REQUIRE(a != nullptr && z != nullptr && longueur != nullptr);
  Interrupt in;
  const auto definir = [&](Value o, Str* cle, double champs, Value v, bool jeter) {
    const Value argv[] = {o, Value::string(cle), Value::number(champs), v, Value::boolean(true), Value(), Value(),
                          Value::boolean(true), Value::boolean(true), Value::boolean(jeter)};
    return intr_define_own(vm, Value(), argv, 10, in);
  };
  // Les deux REJETS (non configurable, non extensible) : faux, rien d'écrit.
  Completion c = definir(g, a, 51, Value::number(9), false);
  CHECK(c.kind == Completion::Kind::Normal && c.value.is_bool() && !c.value.as_bool());
  c = definir(g, z, 51, Value::number(9), false);
  CHECK(c.kind == Completion::Kind::Normal && c.value.is_bool() && !c.value.as_bool());
  CHECK_EQ(ev(vm, u"g.a + ',' + ('z' in g)"), std::string("1,false"));
  // Throw vrai : le même rejet lève (les appelants de defineProperty).
  CHECK(definir(g, a, 51, Value::number(9), true).kind == Completion::Kind::Throw);
  // Une définition qui a lieu : vrai.
  c = definir(t, a, 51, Value::number(9), false);
  CHECK(c.kind == Completion::Kind::Normal && c.value.is_bool() && c.value.as_bool());
  // AUTRE CHOSE qu'un rejet SORT, même Throw faux : une `length` invalide (RangeError,
  // §15.4.5.1 3.d), et un défaut de l'amorce (TypeError nommée).
  c = definir(t, longueur, 1, Value::number(1.5), false);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK_EQ(jstest::en_utf8(vm.describe_exception(c.value)).rfind("RangeError", 0), 0u);
  c = definir(t, a, 64, Value::number(9), false);
  REQUIRE(c.kind == Completion::Kind::Throw);
  CHECK(jstest::en_utf8(vm.describe_exception(c.value)).find("défaut de l'amorce") != std::string::npos);
}

// REVIEW FOCUS N° 3 (second volet) : un cycle -> TypeError, jamais une boucle.
TEST(web_js_json_stringify_detects_cycles_and_follows_es51) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var o = {}; o.o = o; JSON.stringify(o)").rfind("TypeError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"var a = []; a[0] = [a]; JSON.stringify(a)").rfind("TypeError", 0), 0u);
  CHECK_EQ(ev(vm, u"JSON.stringify({a: [1, 'x', null, void 0, function(){}], b: void 0, c: new Number(3)})"),
           std::string("{\"a\":[1,\"x\",null,null,null],\"c\":3}"));
  CHECK_EQ(ev(vm, u"JSON.stringify('\"\\\\\\n\\u0001')"), std::string("\"\\\"\\\\\\n\\u0001\""));
  CHECK_EQ(ev(vm, u"JSON.stringify({a: 1, b: [2]}, null, 2)"), std::string("{\n  \"a\": 1,\n  \"b\": [\n    2\n  ]\n}"));
  CHECK_EQ(ev(vm, u"JSON.stringify({a: 1, b: 2}, ['b'])"), std::string("{\"b\":2}"));
  CHECK_EQ(ev(vm, u"JSON.stringify({ toJSON: function(){ return 5 } }) + JSON.stringify(NaN) + JSON.stringify(void 0)"),
           std::string("5nullundefined"));
  CHECK_EQ(ev(vm, u"var x = {}; JSON.stringify([x, x])"), std::string("[{},{}]"));   // partagé n'est PAS cyclique
}

TEST(web_js_json_stringify_follows_the_rest_of_es51) {
  Heap h;
  Vm vm(h);
  // Les primitives enveloppées, les non finis, -0, un tableau à trou.
  CHECK_EQ(ev(vm, u"JSON.stringify([new String('s'), new Boolean(false), Infinity, -Infinity, -0, [ , 1]])"),
           std::string("[\"s\",false,null,null,0,[null,1]]"));
  // Le remplaçant FONCTION : `this` le porteur, la clé en CHAÎNE (un indice compris).
  CHECK_EQ(ev(vm, u"JSON.stringify({a: [1, 2]}, function(k, v){ return typeof v === 'number' ? k + typeof k : v })"),
           std::string("{\"a\":[\"0string\",\"1string\"]}"));
  CHECK_EQ(ev(vm, u"var o2 = {a: 1}; JSON.stringify(o2, function(k, v){ return k === '' ? v : (this === o2 ? 'T' : 'F') })"),
           std::string("{\"a\":\"T\"}"));
  // La liste : nombres et chaînes (et leurs enveloppes), sans doublon, dans SON ordre.
  CHECK_EQ(ev(vm, u"JSON.stringify({1: 'u', b: 2, a: 3}, ['a', 1, new String('b'), 'a', {}, true])"),
           std::string("{\"a\":3,\"1\":\"u\",\"b\":2}"));
  // `space` : nombre borné à 10, chaîne tronquée à 10, enveloppes, < 1 ignoré.
  CHECK_EQ(ev(vm, u"JSON.stringify([1], null, 20).length + ',' + JSON.stringify([1], null, new Number(1)) + ','"
                  u" + JSON.stringify([1], null, '--------------') + ',' + JSON.stringify([1], null, 0.9) + ','"
                  u" + JSON.stringify({}, null, 2) + JSON.stringify([], null, 2)"),
           std::string("15,[\n 1\n],[\n----------1\n],[1],{}[]"));
  // toJSON reçoit la clé ; un toJSON non appelable est ignoré ; Date viendra en 14.
  CHECK_EQ(ev(vm, u"JSON.stringify({k: {toJSON: function(c){ return c + '!' }}, z: {toJSON: 3}})"),
           std::string("{\"k\":\"k!\",\"z\":{\"toJSON\":3}}"));
  // Les unités de contrôle en \u00xx MINUSCULE ; U+007F et l'unité 0x2028 telles quelles.
  CHECK_EQ(ev(vm, u"JSON.stringify('\\u001f\\b\\f\\r\\t\\u007f\\u2028')"),
           std::string("\"\\u001f\\b\\f\\r\\t\x7f\xe2\x80\xa8\""));
  // L'appel est RÉENTRANT : un toJSON qui rappelle JSON.stringify a son propre état.
  CHECK_EQ(ev(vm, u"var y = {toJSON: function(){ return JSON.stringify([this.v], null, 1) }, v: 1}; JSON.stringify([y, [y]], null, 2)"),
           std::string("[\n  \"[\\n 1\\n]\",\n  [\n    \"[\\n 1\\n]\"\n  ]\n]"));
  // La liste : « a property of replacer » -- PAS « own » (m1 de la revue, ronde 1) :
  // un indice HÉRITÉ compte, lu par [[Get]] sur 0..length-1 (node de même). En
  // DERNIER : Array.prototype reste touché pour la suite de ce Vm.
  CHECK_EQ(ev(vm, u"Array.prototype[1] = 'b'; JSON.stringify({a: 1, b: 2}, ['a', , ])"), std::string("{\"a\":1,\"b\":2}"));
}

// RULING DU CONTRÔLEUR (29 octobre) : un substitut ISOLÉ s'écrit échappé (ES2019,
// les navigateurs) ; une PAIRE valide s'écrit telle quelle. Mesuré par longueurs
// pour ne pas dépendre des niveaux d'échappement : `"\ud800"` = 8 unités.
TEST(web_js_json_stringify_escapes_a_lone_surrogate_and_keeps_a_pair) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var s = JSON.stringify('\\uD800'); s.length + s.charAt(1) + s.charAt(2) + s.charAt(3)"),
           std::string("8\\ud"));
  CHECK_EQ(ev(vm, u"JSON.stringify('a\\uDC00b').length"), std::string("10"));
  CHECK_EQ(ev(vm, u"JSON.stringify('\\uD83D\\uDE00').length"), std::string("4"));
  // Les deux moitiés INVERSÉES sont deux isolées ; une clé passe par la même citation.
  CHECK_EQ(ev(vm, u"JSON.stringify('\\uDE00\\uD83D') + JSON.stringify({'\\uDBFF': 1})"),
           std::string("\"\\ude00\\ud83d\"{\"\\udbff\":1}"));
}

// L'AMORCE NE PASSE PAR AUCUN PROTOTYPE QU'UNE PAGE PEUT ÉCRASER : join, Object.keys,
// push, un mutateur (et un accesseur) sur Array.prototype[0] -- la sortie ne change pas.
TEST(web_js_json_survives_a_page_that_overrides_the_prototypes) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var appels = 0, J = JSON; JSON = null;"
                  u" Object.prototype.hasOwnProperty = function(){ appels++; return false };"
                  u" Function.prototype.call = function(){ appels++ };"
                  u" Function.prototype.apply = function(){ appels++ };"
                  u" Array.prototype.join = function(){ appels++; return 'JOIN' };"
                  u" Array.prototype.push = function(){ appels++; return 0 };"
                  u" Object.keys = function(){ appels++; return ['zz'] };"
                  u" Object.defineProperty(Array.prototype, 0, {get: function(){ appels++; return 'P0' },"
                  u"   set: function(v){ appels++ }, configurable: true}); 1") == "1");
  CHECK_EQ(ev(vm, u"J.stringify({a: [1, [2, {b: 'c'}]], d: [[]]}, null, 1)"),
           std::string("{\n \"a\": [\n  1,\n  [\n   2,\n   {\n    \"b\": \"c\"\n   }\n  ]\n ],\n \"d\": [\n  []\n ]\n}"));
  CHECK_EQ(ev(vm, u"J.stringify({a: 1, b: 2}, ['b', 'a'])"), std::string("{\"b\":2,\"a\":1}"));
  CHECK_EQ(ev(vm, u"var r = J.parse('{\"x\": [7, {\"y\": [8]}]}', function(k, v){ return v }); r.x[1].y[0] + r.x[0]"),
           std::string("15"));
  CHECK_EQ(ev(vm, u"var o = {}; o.o = o; try { J.stringify(o) } catch (e) { e instanceof TypeError }"), std::string("true"));
  // toJSON et un remplaçant FONCTION : appelés par %Call, jamais par call/apply de la page.
  CHECK_EQ(ev(vm, u"J.stringify({a: {toJSON: function(){ return 1 }}, b: [2]}, function(k, v){ return v })"),
           std::string("{\"a\":1,\"b\":[2]}"));
  CHECK_EQ(ev(vm, u"appels + ',' + (JSON === null)"), std::string("0,true"));
  // Un TROU dans un tableau de la page HÉRITE de l'accesseur : [[Get]] de la norme l'appelle.
  CHECK_EQ(ev(vm, u"J.stringify([, 1]) + appels"), std::string("[\"P0\",1]1"));
}

// %JsonParse polle : un texte de 4 Mi unités rend la main à un arrêt, la reprise
// rend le bon résultat (le natif n'écrit que dans des objets neufs : rejouable).
TEST(web_js_json_parse_of_a_long_text_yields_to_a_stop) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = '1'; while (s.length < 4194304) s += s; s = '[\"' + s + '\"]'; s.length") == "4194308");
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  const Completion c = vm.eval(u"JSON.parse(s)[0].length", in);
  CHECK(c.kind == Completion::Kind::Interrupted);
  CHECK(appels >= 2);
  Interrupt suite;
  const Completion d = vm.resume(suite);
  REQUIRE(d.kind == Completion::Kind::Normal);
  CHECK_EQ(d.value.as_number(), 4194304.0);
  // %JsonQuote de même.
  int appels2 = 0;
  Interrupt in2([&] { return ++appels2 == 2; });
  const Completion e = vm.eval(u"JSON.stringify(s).length", in2);
  CHECK(e.kind == Completion::Kind::Interrupted);
  Interrupt suite2;
  const Completion f = vm.resume(suite2);
  REQUIRE(f.kind == Completion::Kind::Normal);
  CHECK_EQ(f.value.as_number(), 4194312.0);   // les deux `"` intérieurs échappés, plus les deux de la citation
  // I1 de la revue (ronde 1) : la garde Str::kMaxLength de %JsonQuote. 4 Mi `"`
  // s'écrivent en 8 Mi + 2 unités : RangeError ; 4 Mi - 1 tombent EXACTEMENT sur la
  // limite (2 × 4194303 + 2 = 8388608).
  REQUIRE(ev(vm, u"s = null; var q = '\"'; while (q.length < 4194304) q += q; q.length") == "4194304");
  CHECK_EQ(ev_err(vm, u"JSON.stringify(q)").rfind("RangeError", 0), 0u);
  CHECK_EQ(ev(vm, u"JSON.stringify(q.substring(0, 4194303)).length"), std::string("8388608"));
}

TEST(web_js_json_survives_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'ÉCART, jamais un seuil absolu : l'amorce collecte déjà dans le constructeur.
  const size_t avant = h.collections_for_tests();
  CHECK_EQ(ev(vm, u"var t = JSON.stringify({a: [1, {b: 'c'}], d: 'e'}); JSON.stringify(JSON.parse(t)) === t"), std::string("true"));
  CHECK_EQ(ev(vm, u"JSON.stringify(JSON.parse('[{\"k\": [1, 2]}, 3]', function(k, v){ return typeof v === 'number' ? v + 1 : v }), null, 1)"),
           std::string("[\n {\n  \"k\": [\n   2,\n   3\n  ]\n },\n 4\n]"));
  CHECK(h.collections_for_tests() > avant + 100);
}
