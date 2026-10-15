#include <string>
#include <vector>
#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {
// Tous les jetons d'une source, au but Division sauf quand le précédent
// permet une expression (heuristique de TEST uniquement : l'analyseur réel
// fournit le but). Suffit pour ces cas, qui ne mêlent pas les deux.
std::vector<Token> tous(std::u16string_view src, Goal goal = Goal::Division) {
  Lexer lx(src);
  Interrupt in;
  std::vector<Token> out;
  for (;;) {
    Token t = lx.jeton_suivant(goal, in);
    out.push_back(t);
    if (t.tok == Tok::Eof || t.tok == Tok::Error || t.tok == Tok::Interrupted) break;
  }
  return out;
}
}  // namespace

TEST(web_js_lexer_reads_numbers_in_every_es51_form) {
  const auto t = tous(u"0x1F .5 5. 5e-3 1E+21 010 08 9007199254740993 123456789012345678901234567890");
  REQUIRE(t.size() >= 10);
  CHECK_EQ(t[0].number, 31.0);
  CHECK_EQ(t[1].number, 0.5);
  CHECK_EQ(t[2].number, 5.0);
  CHECK_EQ(t[3].number, 0.005);
  CHECK_EQ(t[4].number, 1e21);
  CHECK_EQ(t[5].number, 8.0);                    // octal hérité, Annexe B
  CHECK_EQ(t[6].number, 8.0);                    // 08 : décimal
  CHECK_EQ(t[7].number, 9007199254740992.0);     // arrondi CORRECT, pas une accumulation
  // 9007199254740993 seul NE discrimine PAS (l'accumulation naive y tombe aussi juste, un
  // seul arrondi final) ; trente chiffres, si : l'accumulation arrondit a chaque pas.
  CHECK_EQ(t[8].number, 123456789012345678901234567890.0);
}

TEST(web_js_lexer_refuses_an_identifier_glued_to_a_number) {
  const auto t = tous(u"3in x");
  CHECK(t.front().tok == Tok::Error);
}

TEST(web_js_lexer_cooks_every_string_escape) {
  const auto t = tous(u"'a\\nb' '\\x41\\u0042' '\\101' 'x\\\ny' '\\q' \"\\0\"");
  REQUIRE(t.size() >= 6);
  CHECK(t[0].text == u"a\nb");
  CHECK(t[1].text == u"AB");
  CHECK(t[2].text == u"A");          // octal hérité
  CHECK(t[3].text == u"xy");         // continuation de ligne : rien n'est ajouté
  CHECK(t[4].text == u"q");
  CHECK(t[5].text == std::u16string(1, u'\0'));
}

TEST(web_js_lexer_reports_an_unterminated_string_with_its_position) {
  const auto t = tous(u"x;\n  'abc\nd'");
  const Token& e = t.back();
  REQUIRE(e.tok == Tok::Error);
  CHECK_EQ(e.line, 2u);
  CHECK_EQ(e.col, 3u);
}

TEST(web_js_lexer_flags_a_newline_for_automatic_semicolon_insertion) {
  const auto t = tous(u"a\nb /*\n*/ c /* */ d\u2028e");
  REQUIRE(t.size() >= 5);
  CHECK(!t[0].newline_before);
  CHECK(t[1].newline_before);     // LF
  CHECK(t[2].newline_before);     // un commentaire multi-ligne VAUT une fin de ligne
  CHECK(!t[3].newline_before);    // un commentaire sur une ligne ne la vaut pas
  CHECK(t[4].newline_before);     // U+2028 est une fin de ligne
}

TEST(web_js_lexer_reads_a_slash_according_to_the_goal_it_is_given) {
  const auto div = tous(u"/b/g", Goal::Division);
  CHECK(div[0].tok == Tok::Punct);
  CHECK(div[0].punct == Punct::Slash);
  const auto re = tous(u"/b[/]\\/c/gi", Goal::RegExp);
  REQUIRE(re[0].tok == Tok::Regex);
  CHECK(re[0].text == u"b[/]\\/c");   // le `/` d'une classe et le `\/` échappé ne ferment pas
  CHECK(re[0].flags == u"gi");
}

TEST(web_js_lexer_treats_html_comment_markers_as_line_comments) {
  const auto t = tous(u"<!-- vieux\nx = 1;\n--> fin\ny");
  // <!-- vieux  ;  x = 1 ;  --> fin  ;  y
  REQUIRE(t.size() >= 6);
  CHECK(t[0].tok == Tok::Ident);
  CHECK(t[0].text == u"x");
  CHECK(t[4].tok == Tok::Ident);
  CHECK(t[4].text == u"y");
}

TEST(web_js_lexer_does_not_read_a_mid_line_arrow_as_a_comment) {
  const auto t = tous(u"a-->b");                 // a-- > b : PAS un commentaire
  REQUIRE(t.size() >= 4);
  CHECK(t[1].punct == Punct::MinusMinus);
  CHECK(t[2].punct == Punct::Gt);
}

TEST(web_js_lexer_reads_an_escaped_identifier_and_recognises_keywords) {
  const auto t = tous(u"\\u0061bc typeof café class");
  CHECK(t[0].tok == Tok::Ident);
  CHECK(t[0].text == u"abc");
  CHECK(t[1].tok == Tok::Keyword);
  CHECK(t[1].kw == Kw::Typeof);
  CHECK(t[2].tok == Tok::Ident);              // non ASCII accepté
  CHECK(t[3].tok == Tok::Keyword);            // réservé pour l'avenir : l'analyseur refusera
  CHECK(t[3].kw == Kw::Class);
}

TEST(web_js_lexer_splits_a_template_into_head_and_tail) {
  Lexer lx(u"`a${x}b`");
  Interrupt in;
  const Token h = lx.jeton_suivant(Goal::RegExp, in);
  REQUIRE(h.tok == Tok::TemplateHead);
  CHECK(h.text == u"a");
  const Token x = lx.jeton_suivant(Goal::Division, in);
  CHECK(x.text == u"x");
  const Token rb = lx.jeton_suivant(Goal::Division, in);
  REQUIRE(rb.punct == Punct::RBrace);
  const Token tl = lx.suite_de_gabarit(in);
  REQUIRE(tl.tok == Tok::TemplateTail);
  CHECK(tl.text == u"b");
}

TEST(web_js_lexer_stops_on_an_interrupt_between_two_tokens) {
  std::u16string src;
  for (int i = 0; i < 200000; ++i) src += u"a ";
  Lexer lx(src);
  Interrupt in([] { return true; });
  in.request_stop();
  const Token t = lx.jeton_suivant(Goal::RegExp, in);
  CHECK(t.tok == Tok::Interrupted);
}
