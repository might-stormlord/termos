// L'OBJET RegExp ET LES FORMES À MOTIF, PAR LA MACHINE (satellite RegExp, R4a à
// R5 ; §11.6, §12.9). N'inclut que harness.hpp et js_eval.hpp. ⚠️ ES5.1, PAS
// ES2015 : là où Node rend autre chose, le cas le dit en commentaire.
#include <cstdio>
#include <string>
#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;
using jstest::ev;
using jstest::ev_err;

namespace {
// La valeur d'un global, lue en DONNÉES (aucun JS) : pour regarder un objet EN VOL.
Value global_de(Vm& vm, Heap& h, std::u16string_view nom) {
  const Property* p = vm.global()->find_own(h.intern(nom));
  return p ? p->value : Value();
}
// L'aide de tableau (R5) : les éléments joints par `|`, undefined écrit `U`. Une
// DÉCLARATION de fonction : ev() la rend en "undefined".
constexpr std::u16string_view kJ =
    u"function j(a){ var s = ''; for (var i = 0; i < a.length; i++) s += (i ? '|' : '') + (a[i] === undefined ? 'U' : a[i]); return s }";
}  // namespace

TEST(web_js_regexp_a_literal_is_an_object_of_class_regexp) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"typeof /a/ + Object.prototype.toString.call(/a/)"), std::string("object[object RegExp]"));
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in /a/g) k += p; k"), std::string(""));
  CHECK_EQ(ev(vm, u"var r = /a\\/b[/]/gim; r.source + '|' + r.global + r.ignoreCase + r.multiline + r.lastIndex"),
           std::string("a\\/b[/]|truetruetrue0"));
}

// ES5.1 §7.8.5 et annexe E : un objet NEUF à chaque évaluation -- et le MÊME
// programme (§11.6 : « deux évaluations partagent le programme, jamais l'état »).
TEST(web_js_regexp_each_evaluation_of_a_literal_creates_a_new_object_sharing_the_program) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"function f(){ return /a/g } var r1 = f(); r1.lastIndex = 3; '' + (f() !== f()) + f().lastIndex"),
           std::string("true0"));
  REQUIRE(ev(vm, u"var a = f(), b = f(); 0") == "0");
  const Value a = global_de(vm, h, u"a"), b = global_de(vm, h, u"b");
  REQUIRE(a.is_object() && b.is_object());
  REQUIRE(a.as_obj()->cell_kind() == CellKind::Regex);
  CHECK(a.as_obj() != b.as_obj());
  CHECK(&static_cast<Regex*>(a.as_obj())->program() == &static_cast<Regex*>(b.as_obj())->program());
}

// ES5.1 §7.8.5 (dernière phrase) et §16 : l'erreur d'un littéral est PRÉCOCE.
TEST(web_js_regexp_an_invalid_literal_is_an_early_error) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var x = 1; /(/").rfind("SyntaxError: expression régulière invalide : `(` non fermée", 0), 0u);
  CHECK_EQ(ev(vm, u"typeof x"), std::string("undefined"));   // RIEN n'a tourné
  CHECK_EQ(ev_err(vm, u"/a/u"), std::string("SyntaxError: expression régulière invalide : drapeau inconnu `u`"));
  // Par eval et par new Function, l'erreur tombe AVANT la première instruction
  // (revue de R4a, m1) : `y` et `g` témoignent que rien n'a tourné -- une erreur
  // levée à l'ÉVALUATION du littéral laisserait y défini et g à 1.
  CHECK_EQ(ev(vm, u"var r = 'non'; try { eval('var y = 1; /[b-a]/') } catch (e) { r = e.name } r + typeof y"),
           std::string("SyntaxErrorundefined"));
  CHECK_EQ(ev(vm, u"var g = 0, r = ''; try { new Function('g = 1; return /(/') } catch (e) { r = e.name } r + g"),
           std::string("SyntaxError0"));
  CHECK_EQ(ev(vm, u"g = 0; try { new Function('g = 1; return /(/')() } catch (e) {} '' + g"), std::string("0"));
}

// DÉCISION n° 6 : l'analyseur tranche DÉJÀ division/motif (phase A). Témoins de
// non-régression : les lectures de DIVISION sont vertes avant cette tâche.
TEST(web_js_regexp_the_parser_tells_a_slash_from_a_pattern) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var a = 8, b = 2, c = 2; a / b / c"), std::string("2"));
  CHECK_EQ(ev(vm, u"var x = /=/; x.source"), std::string("="));
  CHECK_EQ(ev(vm, u"var g = 2; (g)/2/1"), std::string("1"));
  // `'' +` : jstest::texte écrit un nombre par %.17g (« nan ») ; la chaîne JS dit NaN.
  CHECK_EQ(ev(vm, u"'' + ({}) / 2"), std::string("NaN"));
  CHECK_EQ(ev(vm, u"{}/a/g.source"), std::string("a"));                       // un BLOC, puis un motif
  // Une ligne qui COMMENCE par `/` continue l'expression : pas d'ASI (ES5.1 §7.9.2).
  CHECK_EQ(ev(vm, u"var x = 4, g = { exec: function(){ return 2 } }; var a = 8\n/x/g.exec('x'); a"), std::string("1"));
  CHECK_EQ(ev(vm, u"(function(){ return /b/ })().source"), std::string("b"));
}

// §12.9 et ES5.1 §15.10.7 : les attributs des propriétés d'une instance.
TEST(web_js_regexp_the_instance_properties_have_es51_attributes) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(/a/, 'lastIndex'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("truefalsefalse"));
  // ES5.1 : `source` est une propriété PROPRE de données (ES2015 en fait un accesseur
  // de RegExp.prototype : Node lève ici).
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(/a/, 'source'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("falsefalsefalse"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.source = 'b'; r.global = false; r.source + r.global"), std::string("atrue"));
  // ES5.1 : `source` est propre et non configurable (Node : un accesseur hérité, delete rend true).
  CHECK_EQ(ev(vm, u"'' + delete /a/.lastIndex + delete /a/.source"), std::string("falsefalse"));
}

// ES5.1 §15.10.6 : « The RegExp prototype object is itself a regular expression
// object » (ES2015 l'a changé en objet ordinaire : Node rend [object Object]).
TEST(web_js_regexp_the_prototype_is_itself_a_regexp) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var P = Object.getPrototypeOf(/a/); Object.prototype.toString.call(P) + P.source + P.global + P.lastIndex"),
           std::string("[object RegExp](?:)false0"));
  CHECK_EQ(ev(vm, u"Object.getPrototypeOf(Object.getPrototypeOf(/a/)) === Object.prototype"), std::string("true"));
}

// Le CHUNK TRACÉ (décision n° 3) : un littéral qui survit à son script garde son
// programme. Sans la trace de porteur_, ASan rapporte une lecture après libération.
TEST(web_js_regexp_cells_survive_the_gc_torture) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'ÉCART, jamais un seuil absolu : l'amorce collecte déjà dans le constructeur.
  const size_t avant = h.collections_for_tests();
  REQUIRE(ev(vm, u"var garde = eval('/x+y/gi'); 0") == "0");
  for (int i = 0; i < 20; ++i) REQUIRE(ev(vm, u"var t = []; for (var k = 0; k < 5; k++) t[k] = /z/; t.length") == "5");
  const Value g = global_de(vm, h, u"garde");
  REQUIRE(g.is_object() && g.as_obj()->cell_kind() == CellKind::Regex);
  CHECK(static_cast<Regex*>(g.as_obj())->program().source == u"x+y");
  CHECK(h.collections_for_tests() - avant > 100);
}

// LA CHARGE DES PROGRAMMES PENDANT LA COMPILATION (Compilation::motifs_) : mille
// littéraux DISTINCTS sous un plafond bas refusent PAR LE TAS, au littéral qui
// déborde -- avec le message NOMMÉ des expressions régulières. Sans la charge, la
// compilation irait au bout hors de tout plafond, et seul le scellement
// (new_chunk) refuserait, sous un autre message.
TEST(web_js_regexp_literal_programs_are_charged_while_compiling) {
  std::u16string src;
  for (int i = 0; i < 1000; ++i) {
    const std::string n = std::to_string(i);
    src += u"/a";
    for (char ch : n) src += static_cast<char16_t>(ch);
    src += u"/;";
  }
  {
    Heap h;   // témoin : sans plafond bas, le même script compile
    Interrupt in;
    CompileError err;
    CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) != nullptr);
  }
  Heap h;
  h.set_limits_for_tests(64u * 1024u, 128u * 1024u);
  Interrupt in;
  CompileError err;
  CHECK(Compiler::compile(h, src, CompileMode::Program, in, err) == nullptr);
  CHECK(err.heap);
  CHECK(err.message.find(u"expressions régulières") != std::u16string::npos);
}

// --- R4b : RegExp, exec, test, toString (ES5.1 §15.10.3-.4, §15.10.6.2-.4) -------

TEST(web_js_regexp_exec_returns_index_input_and_captures) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var m = /(a)|b/.exec('xb'); m.length + ',' + m.index + ',' + m.input + ',' + (m[1] === undefined) + ',' + m[0]"),
           std::string("2,1,xb,true,b"));
  CHECK_EQ(ev(vm, u"var r = /a/g; var s = 'aXa'; var t = '' + r.exec(s).index + r.lastIndex;"
                  u" t += r.exec(s).index + '' + r.lastIndex; t += r.exec(s) + '' + r.lastIndex; t"),
           std::string("0123null0"));
  CHECK_EQ(ev(vm, u"/a/.test('cat') + ',' + /^a/.test('cat')"), std::string("true,false"));
  // L'ordre de 11c (indices d'abord) ; Node ajoute `groups` (ES2018).
  CHECK_EQ(ev(vm, u"var k = ''; for (var p in /(a)/.exec('a')) k += p + ','; k"), std::string("0,1,index,input,"));
}

// ES5.1 §15.10.6.2, étape par étape -- TROIS écarts avec ES2015 (Node) ici, dits un par un.
TEST(web_js_regexp_exec_follows_es51_for_last_index) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = /a/; r.lastIndex = 5; r.exec('xa').index + ',' + r.lastIndex"), std::string("1,5"));
  // Étape 9.a : un échec écrit lastIndex = 0 MÊME SANS g (ES2015 : Node laisse 5).
  CHECK_EQ(ev(vm, u"var r = /a/; r.lastIndex = 5; r.exec('b'); r.lastIndex"), std::string("0"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 9; r.exec('a') + ',' + r.lastIndex"), std::string("null,0"));
  // i < 0 : null et 0 (ES2015 fait ToLength(-1) = 0 : Node rend "a,1").
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = -1; r.exec('a') + ',' + r.lastIndex"), std::string("null,0"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 1.9; r.exec('aa').index"), std::string("1"));
  // L'ORDRE : ToString(string) (étape 2) AVANT ToInteger(lastIndex) (étape 5), qui
  // exécute valueOf -- même sans g (étape 5 précède l'étape 7).
  CHECK_EQ(ev(vm, u"var log = ''; var r = /a/; r.lastIndex = { valueOf: function(){ log += 'v'; return 0 } };"
                  u" r.exec({ toString: function(){ log += 's'; return 'a' } }); log"), std::string("sv"));
  // RegExp.prototype EST une RegExp (ES5.1 §15.10.6 ; Node lève).
  CHECK_EQ(ev(vm, u"RegExp.prototype.exec.call(RegExp.prototype, 'z')[0] === ''"), std::string("true"));
}

TEST(web_js_regexp_exec_and_to_string_check_their_receiver) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"RegExp.prototype.exec.call({}, 'a')"), std::string("THROW"));
  CHECK_EQ(ev(vm, u"RegExp.prototype.test.call(null, 'a')"), std::string("THROW"));       // this BRUT
  CHECK_EQ(ev(vm, u"RegExp.prototype.toString.call({})"), std::string("THROW"));
  // ES5.1 §15.10.6.2 : le receveur (étape 1) AVANT ToString(string) (étape 2) et
  // AVANT la lecture de lastIndex -- ni le toString ni l'accesseur ne tournent. Le
  // garde de %RegexExecRaw lèverait aussi une TypeError, mais APRÈS eux (revue R4b, I1).
  CHECK_EQ(ev(vm, u"var log = '', t; try { RegExp.prototype.exec.call({}, { toString: function(){ log += 's'; return 'a' } }) }"
                  u" catch (e) { t = e.name } log + t"), std::string("TypeError"));
  CHECK_EQ(ev(vm, u"var log = '', t; try { RegExp.prototype.test.call({}, { toString: function(){ log += 's'; return 'a' } }) }"
                  u" catch (e) { t = e.name } log + t"), std::string("TypeError"));
  CHECK_EQ(ev(vm, u"var log = '', t; try { RegExp.prototype.exec.call({ get lastIndex(){ log += 'g'; return 0 } }, 'a') }"
                  u" catch (e) { t = e.name } log + t"), std::string("TypeError"));
  CHECK_EQ(ev(vm, u"/a\\/b/g.toString() + RegExp.prototype.toString.call(/x/im) + RegExp.prototype"),
           std::string("/a\\/b/g/x/im/(?:)/"));
}

TEST(web_js_regexp_the_constructor_follows_15_10_3_and_15_10_4) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"String(new RegExp('a\\nb')) + '|' + new RegExp('/').source + '|' + new RegExp('').source"),
           std::string("/a\\nb/|\\/|(?:)"));
  CHECK_EQ(ev(vm, u"new RegExp('a', 'gi').global + ',' + new RegExp(undefined).source + ',' + RegExp('x').source"),
           std::string("true,(?:),x"));
  CHECK_EQ(ev(vm, u"var r = /a/g; (RegExp(r) === r) + ',' + (new RegExp(r) === r) + ',' + new RegExp(r).global"),
           std::string("true,false,true"));
  CHECK_EQ(ev(vm, u"var log = ''; new RegExp({ toString: function(){ log += 'p'; return 'a' } },"
                  u" { toString: function(){ log += 'f'; return 'g' } }); log"), std::string("pf"));
  CHECK_EQ(ev(vm, u"RegExp.length + ',' + (RegExp.prototype.constructor === RegExp) + ',' + (/a/.constructor === RegExp)"),
           std::string("2,true,true"));
  CHECK_EQ(ev(vm, u"var d = Object.getOwnPropertyDescriptor(RegExp, 'prototype'); '' + d.writable + d.enumerable + d.configurable"),
           std::string("falsefalsefalse"));
  CHECK_EQ(ev_err(vm, u"new RegExp('(')").rfind("SyntaxError: expression régulière invalide", 0), 0u);
  CHECK_EQ(ev_err(vm, u"new RegExp('a', 'gg')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev_err(vm, u"new RegExp('a', 'u')").rfind("SyntaxError", 0), 0u);     // ES5.1 (Node accepte)
  CHECK_EQ(ev_err(vm, u"new RegExp(/a/g, 'i')").rfind("TypeError", 0), 0u);      // ES5.1 (Node rend /a/i)
}

// Review Focus n° 1 : PAR new RegExp, un motif construit à l'exécution.
TEST(web_js_regexp_the_constructor_refuses_huge_and_deep_patterns_by_name) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev_err(vm, u"var s = '('; while (s.length < 100000) s += s; new RegExp(s)"),
           std::string("SyntaxError: expression régulière invalide : motif trop long (65536 unités au plus)"));
  CHECK_EQ(ev_err(vm, u"var s = '('; while (s.length < 512) s += s; new RegExp(s)")
               .rfind("SyntaxError: expression régulière invalide : imbrication de groupes trop profonde (256", 0), 0u);
}

// §12.9, la ligne lastIndex : non configurable, donc JAMAIS un accesseur.
TEST(web_js_regexp_last_index_is_a_load_bearing_attribute) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"Object.defineProperty(/a/, 'lastIndex', { get: function(){ return 0 } })"), std::string("THROW"));
  // §8.12.9 permet writable: true -> false sur une non configurable ; alors le
  // [[Put]](…, true) d'exec lève (étape 11).
  CHECK_EQ(ev(vm, u"var r = /a/g; Object.defineProperty(r, 'lastIndex', { writable: false }); var t;"
                  u" try { r.exec('a') } catch (e) { t = e instanceof TypeError } t"), std::string("true"));
}

// §11.4 : le budget nommé -- une Error VISIBLE, rattrapable, et la main rendue.
TEST(web_js_regexp_catastrophic_backtracking_is_a_named_error) {
  Heap h;
  Vm vm(h);
  vm.set_regex_step_budget_for_tests(200000);
  REQUIRE(ev(vm, u"var s = ''; for (var i = 0; i < 30; i++) s += 'a'; s.length") == "30");
  CHECK_EQ(ev_err(vm, u"/(a*)*b/.test(s)"), std::string("Error: expression régulière : budget de retour arrière épuisé"));
  CHECK_EQ(ev(vm, u"var t; try { /(a+)+b/.test(s) } catch (e) { t = e instanceof Error } t"), std::string("true"));
  CHECK_EQ(ev(vm, u"/(a+)+b/.test('aaab')"), std::string("true"));
}

// LE CAS QUE LA SPEC NOMME (§11.5). Un appariement coupé par un Stop REPART DU MÊME
// INDEX : lastIndex n'a pas bougé pendant le vol. `(a+)+c` échoue en ~2^18 pas à la
// position 0, PUIS `a` y réussit. ⚠️ SEULE LA LECTURE EN VOL DISCRIMINE : la reprise
// ne rejoue que le CallIntrinsic, dont l'argument `%ToInteger(R.lastIndex)` est
// DÉJÀ sur la pile -- un exec qui écrirait lastIndex avant l'appariement rendrait
// quand même "0,1" à la reprise (mesuré, mutation (b) de R4b). L'assertion finale
// vérifie le résultat, pas le défaut.
TEST(web_js_regex_an_interrupted_match_restarts_from_the_same_index) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 18) s += 'a'; s += 'b'; var r = /(a+)+c|a/g; 0") == "0");
  int appels = 0;
  Interrupt in([&] { return ++appels >= 2; });
  Completion c = vm.eval(u"var m = r.exec(s); m.index + ',' + r.lastIndex", in);
  REQUIRE(c.kind == Completion::Kind::Interrupted);
  // EN VOL : lastIndex, lu en DONNÉES, vaut toujours 0 (§11.5 : écrit APRÈS).
  const Value r = global_de(vm, h, u"r");
  REQUIRE(r.is_object());
  CHECK_EQ(jstest::texte(r.as_obj()->find_own(h.intern(u"lastIndex"))->value), std::string("0"));
  Interrupt suite;
  c = vm.resume(suite);
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("0,1"));
}

TEST(web_js_regexp_natives_survive_the_gc_torture_and_interruptions) {
  Heap h;
  h.set_gc_stress_for_tests(true);
  Vm vm(h);
  // L'ÉCART, jamais un seuil absolu : l'amorce collecte déjà dans le constructeur.
  const size_t avant = h.collections_for_tests();
  int appels = 0;
  Interrupt in([&] { return (++appels % 2) == 0; });
  Completion c = vm.eval(u"var n = 0; for (var i = 0; i < 20; i++) { var m = new RegExp('(b)(c)?', 'g').exec('abcab' + i);"
                         u" n += m.index + m[1].length + (m[2] === undefined ? 0 : 1) } n", in);
  for (int k = 0; c.kind == Completion::Kind::Interrupted && k < 100000; ++k) {
    Interrupt suite([&] { return (++appels % 2) == 0; });
    c = vm.resume(suite);
  }
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(c.value.as_number(), 20.0 * (1 + 1 + 1));
  CHECK(h.collections_for_tests() - avant > 100);
}

namespace {
// LE MUR BALAYÉ (le patron du banc du refus de test_web_js_vm.cpp) : un mur à
// `vivants + marge + delta`, delta balayé par pas de `pas` sur `balayage` octets ;
// chaque position rend le résultat exact -- jamais un autre, jamais un Abort --
// et l'ensemble a rejoué au moins une instruction.
struct Balayage {
  int faux = 0, aborts = 0;
  size_t rejeux = 0, positions = 0;
};
Balayage balayer(std::u16string_view prep, std::u16string_view corps, const std::string& attendu, size_t marge,
                 size_t balayage, size_t pas) {
  Balayage b;
  for (size_t delta = 0; delta < balayage; delta += pas, ++b.positions) {
    Heap h;
    Vm vm(h);
    if (ev(vm, prep) != "0") {
      ++b.faux;
      continue;
    }
    const size_t mur = h.live_bytes_for_tests() + marge + delta;
    h.set_limits_for_tests(mur, mur);
    const std::string r = ev(vm, corps);
    if (r == "ABORT") {
      if (b.aborts++ == 0) std::printf("    [mur] abort delta=%zu\n", delta);
    } else if (r != attendu) {
      if (b.faux++ == 0) std::printf("    [mur] delta=%zu : %s\n", delta, r.c_str());
    }
    b.rejeux += vm.retries_for_tests();
  }
  return b;
}
}  // namespace

// LE REFUS DE NewRegex (revue de R4a, m2) : regexp_instancier rend nullptr AVANT
// tout effet, l'opcode fait refus_du_tas() -- la collecte, puis l'instruction
// rejouée. Le littéral EMPRUNTE son programme : seuls la cellule, la Str de
// `source` et les cinq places refusent.
TEST(web_js_regexp_a_literal_refused_by_the_heap_is_replayed) {
  const Balayage b = balayer(u"0", u"var t = ''; for (var i = 0; i < 8; i++) { var r = /a/g; t += r.source + r.global + r.lastIndex } t",
                             "atrue0atrue0atrue0atrue0atrue0atrue0atrue0atrue0", 4096, 3072, 24);
  CHECK_EQ(b.faux, 0);
  CHECK_EQ(b.aborts, 0);
  CHECK(b.rejeux >= b.positions / 2);
  std::printf("    [mur NewRegex] %zu positions, %zu rejeux\n", b.positions, b.rejeux);
}

// LE REFUS DE new_regex (revue de R4a, m2), PAR new RegExp : le programme POSSÉDÉ
// (un motif de 1 024 unités, plusieurs Kio) est chargé APRÈS l'allocation de la
// cellule -- un mur qui tombe entre les deux détruit la cellule non enfilée et
// rend ses octets. Une asymétrie fait tomber l'assert de ~Heap en Debug.
// La marge couvre un tour entier (le motif, son programme, la Str de `source`) :
// à 24 Kio, 71 positions sur 512 avortaient APRÈS leur rejeu -- un vrai plafond, mesuré.
TEST(web_js_regexp_a_constructed_regexp_refused_by_the_heap_is_replayed) {
  const Balayage b = balayer(u"var P = 'a'; while (P.length < 1024) P += P; 0",
                             u"var t = ''; for (var i = 0; i < 4; i++) t += new RegExp(P + i, 'g').source.length + ','; t",
                             "1025,1025,1025,1025,", 40960, 49152, 768);
  CHECK_EQ(b.faux, 0);
  CHECK_EQ(b.aborts, 0);
  CHECK(b.rejeux >= b.positions / 2);
  std::printf("    [mur new RegExp] %zu positions, %zu rejeux\n", b.positions, b.rejeux);
}

// --- R5 : String.prototype.{match, replace, search, split} à motif (ES5.1
// §15.5.4.10-.12, .14). Chaque attendu rejoué contre Node v20.20.0 : ici, ES5.1 et
// ES2015 ne diffèrent pas. ---

TEST(web_js_regexp_match_and_search_follow_15_5_4_10_and_12) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, kJ) == "undefined");
  CHECK_EQ(ev(vm, u"j('abcabc'.match(/b/g)) + ',' + 'abcabc'.match(/b/).index + ',' + 'abc'.match(/x/g) + ',' + 'abc'.match(/x/)"),
           std::string("b|b,1,null,null"));
  CHECK_EQ(ev(vm, u"j('a1b22'.match(/\\d*/g))"), std::string("|1||22|"));              // le +1 sur un vide
  CHECK_EQ(ev(vm, u"'abc'.match('b').index + ',' + 'a.c'.match('.')[0]"), std::string("1,a"));   // new RegExp(x)
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 2; 'aaa'.match(r).length + ',' + r.lastIndex"), std::string("3,0"));
  CHECK_EQ(ev(vm, u"'aaa'.match(/^a/gm).length"), std::string("1"));
  CHECK_EQ(ev(vm, u"'abcb'.search(/b/) + ',' + 'abc'.search(/x/)"), std::string("1,-1"));
  CHECK_EQ(ev(vm, u"var r = /b/g; r.lastIndex = 3; 'abcb'.search(r) + ',' + r.lastIndex"), std::string("1,3"));
  CHECK_EQ(ev_err(vm, u"'a+b'.search('+')").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(ev(vm, u"String.prototype.match.call(null, /a/)"), std::string("THROW"));
  // REVIEW FOCUS n° 5, par les méthodes de chaîne : Canonicalize ne replie ni vers
  // l'ASCII (İ, ı) ni vers plusieurs unités (ß -> SS) ; ẞ (U+1E9E) n'est pas ß.
  CHECK_EQ(ev(vm, u"'iIİı'.match(/İ/gi).length + ',' + 'ıiI'.search(/İ/i) + ',' + 'İ'.replace(/i/i, 'x')"),
           std::string("1,-1,İ"));
  CHECK_EQ(ev(vm, u"'ßSSssẞ'.match(/ß/gi).length + ',' + 'ß'.search(/ss/i) + ',' + 'SS'.replace(/ß/i, 'x') + ','"
                  u" + 'ẞ'.search(/ß/i)"),
           std::string("1,-1,SS,-1"));
}

TEST(web_js_regexp_replace_expands_table_22) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'aaa'.replace(/a/, 'b') + ',' + 'aaa'.replace(/a/g, 'b')"), std::string("baa,bbb"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)/, '[$1$2$01$10$0$$$&$`$\\']')"), std::string("a[b$2bb0$0$bac]c"));
  CHECK_EQ(ev(vm, u"'$1,$2'.replace(/(\\$(\\d))/g, '$$1-$1$2')"), std::string("$1-$11,$1-$22"));   // l'exemple d'ES5.1
  CHECK_EQ(ev(vm, u"'aaaaaaaaaa,aaaaaaaaaaaaaaa'.replace(/^(a+)\\1*,\\1+$/, '$1')"), std::string("aaaaa"));  // le PGCD de §15.10.2.5
  // ⚠️ ÉCART À LA LETTRE D'ES5.1 (§15.5.4.10 étape 8.f, previousLastIndex) : elle
  // rendrait le vide en 2 DEUX fois, ">a\n>>b". Le défaut corrigé par ES2015, celui
  // qu'aucun moteur n'a eu : on suit Node (builtins_boot.cpp, tousLesResultats).
  CHECK_EQ(ev(vm, u"'x'.replace(/(?:)/g, '-') + '|' + 'a\\nb'.replace(/^/gm, '>')"), std::string("-x-|>a\n>b"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)/g, '$11') + 'abc'.replace(/b/, '$')"), std::string("ab1ca$c"));
  CHECK_EQ(ev(vm, u"var r = /x/; 'xx'.replace(r, 'y') + r.lastIndex"), std::string("yx0"));
}

TEST(web_js_regexp_replace_calls_back_with_captures_offset_and_string) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"'abc'.replace(/(b)(x)?/, function(m, c1, c2, off, s){ return m + '/' + c1 + '/' + c2 + '/' + off + '/' + s })"),
           std::string("ab/b/undefined/1/abcc"));
  CHECK_EQ(ev(vm, u"var log = ''; 'ab'.replace(/(a)|(b)/g, function(){ log += arguments.length + ':'; return '' }); log"),
           std::string("5:5:"));
  CHECK_EQ(ev(vm, u"'abc'.replace(/b/g, function(){ return { toString: function(){ return 'Z' } } })"), std::string("aZc"));
  // L'apply capturé : écraser Function.prototype.apply ne change rien.
  CHECK_EQ(ev(vm, u"Function.prototype.apply = null; 'abc'.replace(/(b)/, function(m, c){ return c + c })"), std::string("abbc"));
}

// REVIEW FOCUS n° 7 : TOUS les appariements, PUIS les rappels. Un moteur qui
// entrelace verrait lastIndex = 7 > 3 après le premier rappel et rendrait "baa".
TEST(web_js_regexp_replace_collects_every_match_before_calling_back) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = /a/g; 'aaa'.replace(r, function(){ r.lastIndex = 7; return 'b' }) + ',' + r.lastIndex"),
           std::string("bbb,7"));
  CHECK_EQ(ev(vm, u"var n = 0; 'aaa'.replace(/a/g, function(){ n++; return '' }); n"), std::string("3"));
}

// REVIEW FOCUS n° 8 : les captures ÉPISSÉES (undefined compris), la limite comptée
// sur les captures aussi. Les exemples sont ceux d'ES5.1 §15.5.4.14.
TEST(web_js_regexp_split_splices_captures_and_honours_the_limit) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, kJ) == "undefined");
  CHECK_EQ(ev(vm, u"j('A<B>bold</B>and<CODE>coded</CODE>'.split(/<(\\/)?([^<>]+)>/))"),
           std::string("A|U|B|bold|/|B|and|U|CODE|coded|/|CODE|"));
  CHECK_EQ(ev(vm, u"j('A<B>bold</B>'.split(/<(\\/)?([^<>]+)>/, 4))"), std::string("A|U|B|bold"));
  CHECK_EQ(ev(vm, u"j('ab'.split(/a*?/)) + '#' + j('ab'.split(/a*/)) + '#' + ''.split(/a*/).length + '#' + ''.split(/b/).length"),
           std::string("a|b#|b#0#1"));
  CHECK_EQ(ev(vm, u"j('test'.split(/(?:)/)) + '#' + j('a,b'.split(/(,)/)) + '#' + 'abc'.split(/b/, 0).length"),
           std::string("t|e|s|t#a|,|b#0"));
  // La limite tombe AU MILIEU des captures (3 : la capture `undefined` comprise ; 2 : avant elle).
  CHECK_EQ(ev(vm, u"j('abc'.split(/(b)|(x)/, 3)) + '#' + j('abc'.split(/(b)|(x)/, 2))"), std::string("a|b|U#a|b"));
  CHECK_EQ(ev(vm, u"var r = /,/g; r.lastIndex = 2; 'a,b'.split(r).length + ',' + r.lastIndex"), std::string("2,2"));
  CHECK_EQ(ev(vm, u"var log = ''; 'a,b'.split({ toString: function(){ log += 's'; return ',' } },"
                  u" { valueOf: function(){ log += 'l'; return 2 } }); log"), std::string("ls"));   // 12b, toujours vert
}

// %SetLastIndex est un [[Put]](…, true) : un lastIndex NON INSCRIPTIBLE lève une
// TypeError et garde sa valeur (5) -- un %SetLastIndex qui écrirait quand même
// laisserait 0 (l'exec qui suit lèverait aussi, mais trop tard).
TEST(web_js_regexp_match_and_replace_put_last_index_with_throw) {
  Heap h;
  Vm vm(h);
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 5; Object.defineProperty(r, 'lastIndex', { writable: false });"
                  u" var t; try { 'aaa'.match(r) } catch (e) { t = e.name } t + r.lastIndex"), std::string("TypeError5"));
  CHECK_EQ(ev(vm, u"var r = /a/g; r.lastIndex = 5; Object.defineProperty(r, 'lastIndex', { writable: false });"
                  u" var t; try { 'aaa'.replace(r, 'b') } catch (e) { t = e.name } t + r.lastIndex"), std::string("TypeError5"));
  // search et split NE TOUCHENT PAS lastIndex : un lastIndex figé ne les gêne pas.
  CHECK_EQ(ev(vm, u"var r = /a/; Object.defineProperty(r, 'lastIndex', { writable: false }); 'xa'.search(r) + ',' + 'a,b'.split(/,/).length"),
           std::string("1,2"));
}

// §11.4 : le budget nommé traverse les quatre méthodes -- une Error, jamais un
// « pas trouvé » (search -1, split [S], match null, replace S inchangée).
TEST(web_js_regexp_string_methods_surface_the_named_budget_error) {
  Heap h;
  Vm vm(h);
  vm.set_regex_step_budget_for_tests(200000);
  REQUIRE(ev(vm, u"var s = ''; for (var i = 0; i < 30; i++) s += 'a'; s.length") == "30");
  const std::string budget = "Error: expression régulière : budget de retour arrière épuisé";
  CHECK_EQ(ev_err(vm, u"s.search(/(a*)*b/)"), budget);
  CHECK_EQ(ev_err(vm, u"s.split(/(a*)*b/)"), budget);
  CHECK_EQ(ev_err(vm, u"s.match(/(a*)*b/g)"), budget);
  CHECK_EQ(ev_err(vm, u"s.replace(/(a*)*b/, 'x')"), budget);
}

// §11.5 par %RegexSearch : coupé en vol, il ne rend PAS « pas trouvé » ; la reprise
// rejoue l'appariement en entier et rend la bonne position. `(a+)+c` coûte ~2^14
// pas, un poll chacun, contre quelques dizaines d'instructions avant lui : le
// 1 000e poll tombe DANS regex_search (14 et non 18 : 21 s seul en Debug ASan).
TEST(web_js_regexp_an_interrupted_search_is_replayed) {
  Heap h;
  Vm vm(h);
  REQUIRE(ev(vm, kJ) == "undefined");
  REQUIRE(ev(vm, u"var s = 'a'; while (s.length < 14) s += 'a'; s += 'b'; 0") == "0");
  int appels = 0;
  Interrupt in([&] { return ++appels >= 1000; });
  Completion c = vm.eval(u"s.search(/(a+)+c|b/) + ',' + j(s.split(/(a+)+c|b/))", in);
  REQUIRE(c.kind == Completion::Kind::Interrupted);
  Interrupt suite;
  c = vm.resume(suite);
  REQUIRE(c.kind == Completion::Kind::Normal);
  CHECK_EQ(jstest::texte(c.value), std::string("14,aaaaaaaaaaaaaa|U|"));
}
