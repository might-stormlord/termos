#include <stdexcept>
#include <string>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
std::string sx(std::u16string_view src) {
  AstParser p(src);
  Ast ast;
  Interrupt in;
  ParseError err;
  if (!p.parse_program(ast, in, err)) return "ERREUR";
  return ast_to_sexpr_for_tests(ast);
}
ParseError erreur(std::u16string_view src) {   // PAS de REQUIRE : fonction non void
  AstParser p(src);
  Ast ast;
  Interrupt in;
  ParseError err;
  if (p.parse_program(ast, in, err)) throw std::runtime_error("analyse reussie la ou une erreur etait attendue");
  return err;
}
std::u16string repete(std::u16string_view s, int n) {
  std::u16string r;
  for (int i = 0; i < n; ++i) r += s;
  return r;
}
bool contient(const std::u16string& s, std::u16string_view m) { return s.find(m) != std::u16string::npos; }
}  // namespace

// LE FORMAT DE ast_to_sexpr_for_tests, fixé par ces cas : un programme, comme
// un bloc, est la suite de ses instructions séparées par « ; » ; un corps de
// fonction est un (block …) ; une ExprStmt est son expression nue ; un
// opérateur est son symbole JavaScript ; une chaîne est entre guillemets.
TEST(web_js_parser_respects_precedence_and_associativity) {
  CHECK_EQ(sx(u"1+2*3"), std::string("(+ 1 (* 2 3))"));
  CHECK_EQ(sx(u"a-b-c"), std::string("(- (- a b) c)"));
  CHECK_EQ(sx(u"a=b=c"), std::string("(= a (= b c))"));
  CHECK_EQ(sx(u"a||b&&c"), std::string("(|| a (&& b c))"));
  CHECK_EQ(sx(u"!a.b"), std::string("(! (. a b))"));
  CHECK_EQ(sx(u"new F(1).g"), std::string("(. (new F 1) g)"));
  CHECK_EQ(sx(u"a?b:c?d:e"), std::string("(? a b (? c d e))"));
}

TEST(web_js_parser_inserts_semicolons_where_es51_says_and_only_there) {
  CHECK_EQ(sx(u"function f(){ return\n1 }"), std::string("(function f () (block (return); 1))"));
  CHECK_EQ(sx(u"a\n++b"), std::string("a; (++pre b)"));
  CHECK_EQ(sx(u"x\n(1)"), std::string("(call x 1)"));          // PAS d'insertion devant (
  CHECK_EQ(sx(u"a = b\n[0]"), std::string("(= a (index b 0))"));
  CHECK_EQ(sx(u"{ 1\n2 } 3"), std::string("(block 1; 2); 3"));
  CHECK(sx(u"for (a\nb;;) ;") == "ERREUR");                     // jamais dans un en-tête de for
}

TEST(web_js_parser_refuses_a_throw_followed_by_a_newline) {
  const ParseError e = erreur(u"throw\nnew Error()");
  CHECK_EQ(e.line, 1u);
}

TEST(web_js_parser_gives_the_lexer_the_right_goal_for_a_slash) {
  CHECK_EQ(sx(u"x = /a/g"), std::string("(= x /a/g)"));
  CHECK_EQ(sx(u"a / b / c"), std::string("(/ (/ a b) c)"));
  CHECK_EQ(sx(u"if (x) /re/.test(y)"), std::string("(if x (call (. /re/ test) y))"));
}

TEST(web_js_parser_reads_arrow_functions_and_templates) {
  CHECK_EQ(sx(u"(a, b) => a + b"), std::string("(=> (a b) (+ a b))"));
  CHECK_EQ(sx(u"x => x"), std::string("(=> (x) x)"));
  CHECK_EQ(sx(u"() => { return 1 }"), std::string("(=> () (block (return 1)))"));
  CHECK_EQ(sx(u"`a${x}b${y}`"), std::string("(template \"a\" x \"b\" y \"\")"));
}

TEST(web_js_parser_reads_let_as_a_declaration_only_before_an_identifier) {
  CHECK_EQ(sx(u"let x = 1"), std::string("(let (x 1))"));
  CHECK_EQ(sx(u"let = 2"), std::string("(= let 2)"));            // `let` reste un identifiant en ES5
  CHECK(sx(u"const y") == "ERREUR");
}

TEST(web_js_parser_refuses_later_syntax_by_name) {
  CHECK(contient(erreur(u"class A {}").message, u"class"));
  CHECK(contient(erreur(u"function* g(){}").message, u"function*"));
  CHECK(contient(erreur(u"f(...xs)").message, u"..."));
  CHECK(contient(erreur(u"for (x of xs) {}").message, u"of"));
  CHECK(contient(erreur(u"var {a, b} = o").message, u"destructuration"));
}

TEST(web_js_parser_does_not_know_later_globals) {
  CHECK_EQ(sx(u"typeof Map === 'undefined'"), std::string("(=== (typeof Map) \"undefined\")"));
  CHECK_EQ(sx(u"var Set = {}"), std::string("(var (Set (object)))"));
}

TEST(web_js_parser_flags_arguments_and_direct_eval) {
  AstParser p(u"function f(){ return eval('arguments[0]') } function g(){ return arguments }"
              u" function h(){ return () => arguments }");
  Ast ast;
  Interrupt in;
  ParseError err;
  REQUIRE(p.parse_program(ast, in, err));
  const AstNode& prog = ast.nodes[ast.root];
  REQUIRE_EQ(prog.list.size(), size_t(3));
  const AstNode& f = ast.nodes[prog.list[0]];
  const AstNode& g = ast.nodes[prog.list[1]];
  const AstNode& h = ast.nodes[prog.list[2]];
  CHECK((f.flags & kFunHasDirectEval) != 0);
  CHECK((f.flags & kFunUsesArguments) == 0);    // l'occurrence est dans une CHAÎNE
  CHECK((g.flags & kFunUsesArguments) != 0);
  CHECK((h.flags & kFunUsesArguments) != 0);    // la fléchée voit l'arguments de h
}

TEST(web_js_parser_recognises_the_strict_directive_without_applying_it) {
  AstParser p(u"'use strict'; x = 1");
  Ast ast;
  Interrupt in;
  ParseError err;
  REQUIRE(p.parse_program(ast, in, err));
  CHECK((ast.nodes[ast.root].flags & kFunStrict) != 0);
}

// REVIEW FOCUS N° 1 : une source hostile COURTE contre la récursion.
TEST(web_js_parser_a_hundred_thousand_nested_parens_is_a_named_refusal_not_a_crash) {
  const ParseError e = erreur(repete(u"(", 100000) + u"1" + repete(u")", 100000));
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_hundred_thousand_nested_arrays_is_a_named_refusal) {
  const ParseError e = erreur(repete(u"[", 100000) + repete(u"]", 100000));
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_right_associative_chain_counts_as_nesting) {
  const ParseError e = erreur(repete(u"a=", 100000) + u"1");
  CHECK(contient(e.message, u"imbrication"));
}

TEST(web_js_parser_a_long_left_associative_chain_is_NOT_refused) {
  // Du code minifié concatène des centaines de chaînes. Une épine gauche est
  // analysée par une BOUCLE : la refuser serait un faux refus.
  CHECK(sx(u"a" + repete(u"+a", 100000)) != "ERREUR");
  CHECK(sx(u"a" + repete(u".b", 100000)) != "ERREUR");
}

TEST(web_js_parser_stops_on_an_interrupt) {
  std::u16string src;
  for (int i = 0; i < 100000; ++i) src += u"x;";
  AstParser p(src);
  Ast ast;
  Interrupt in;
  in.request_stop();
  ParseError err;
  CHECK(!p.parse_program(ast, in, err));
  CHECK(err.interrupted);
}

// UNE ÉPINE DROITE n'est pas une imbrication non plus : terser compile une
// table de correspondance en UNE conditionnelle chaînée, et une suite de
// `else if` est une boucle. Les refuser serait le même faux refus que pour
// l'épine gauche. Seules la branche ALORS et un `else { if … }` imbriquent.
TEST(web_js_parser_a_long_conditional_else_chain_is_NOT_refused) {
  std::u16string src = u"function f(x){ return ";
  for (int i = 0; i < 100000; ++i) src += u"1===x?a:";
  src += u"b }";
  CHECK(sx(src) != "ERREUR");
  CHECK_EQ(sx(u"a?b:c?d:e?f:g"), std::string("(? a b (? c d (? e f g)))"));
}

TEST(web_js_parser_a_long_else_if_chain_is_NOT_refused) {
  std::u16string src = u"if (x) a;";
  for (int i = 0; i < 100000; ++i) src += u" else if (x) a;";
  src += u" else b";
  CHECK(sx(src) != "ERREUR");
  CHECK_EQ(sx(u"if (a) b; else if (c) d; else e"), std::string("(if a b (if c d e))"));
  CHECK_EQ(sx(u"if (a) b; else if (c) d"), std::string("(if a b (if c d))"));
}

TEST(web_js_parser_the_then_branch_of_a_conditional_still_counts_as_nesting) {
  const ParseError e = erreur(repete(u"a?", 100000) + u"b" + repete(u":c", 100000));
  CHECK(contient(e.message, u"imbrication"));
}
