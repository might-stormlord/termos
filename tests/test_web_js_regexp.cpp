// L'OBJET RegExp ET LES FORMES À MOTIF, PAR LA MACHINE (satellite RegExp, R4a à
// R5 ; §11.6, §12.9). N'inclut que harness.hpp et js_eval.hpp. ⚠️ ES5.1, PAS
// ES2015 : là où Node rend autre chose, le cas le dit en commentaire.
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
  CHECK_EQ(ev(vm, u"var r = 'non'; try { eval('/[b-a]/') } catch (e) { r = e instanceof SyntaxError } r"),
           std::string("true"));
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
