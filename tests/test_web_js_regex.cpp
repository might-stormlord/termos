// LE MOTEUR DE MOTIFS, SEUL (satellite RegExp, tâches R1 à R3 ; §11 de la spec).
// La feuille web/js/regex se teste SANS machine, SANS tas, SANS Vm : un motif et
// un sujet sont des chaînes. N'inclut que harness.hpp et web/js/js.hpp.
#include <chrono>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>
#include "harness.hpp"
#include "web/js/js.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

namespace {

std::string u8(std::u16string_view s) {
  std::string r;
  for (char16_t c : s) {
    if (c >= 0x20 && c < 0x7F) { r += static_cast<char>(c); continue; }
    char b[8];
    std::snprintf(b, sizeof b, "\\u%04x", static_cast<unsigned>(c));
    r += b;
  }
  return r;
}

// UTF-8 (BMP) : les messages d'erreur, accentués.
std::string utf8(std::u16string_view s) {
  std::string r;
  for (char16_t c : s) {
    if (c < 0x80) r += static_cast<char>(c);
    else if (c < 0x800) { r += static_cast<char>(0xC0 | (c >> 6)); r += static_cast<char>(0x80 | (c & 0x3F)); }
    else { r += static_cast<char>(0xE0 | (c >> 12)); r += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
           r += static_cast<char>(0x80 | (c & 0x3F)); }
  }
  return r;
}

// "OK", "SyntaxError: <message>" ou "INTERROMPUE".
std::string compile_txt(std::u16string_view motif, std::u16string_view drapeaux = u"") {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  switch (regex_compile(motif, drapeaux, in, p, err)) {
    case RegexCompil::Ok: return "OK";
    case RegexCompil::Syntaxe: return "SyntaxError: " + utf8(err);
    case RegexCompil::Interrompue: return "INTERROMPUE";
  }
  return "?";
}

std::string dis(std::u16string_view motif, std::u16string_view drapeaux = u"") {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  if (regex_compile(motif, drapeaux, in, p, err) != RegexCompil::Ok) return "SyntaxError: " + utf8(err);
  return regex_disassemble_for_tests(p);
}

}  // namespace

// ---------------------------------------------------------------- R1 : la grammaire

TEST(web_js_regex_compiles_the_es51_grammar) {
  for (const char16_t* m : {u"a|ab", u"((a)|(ab))((c)|(bc))", u"a[a-z]{2,4}?", u"(?:x)(?=y)(?!z)", u"^a$", u"\\bx\\B",
                            u"\\d\\D\\s\\S\\w\\W", u"\\f\\n\\r\\t\\v\\0\\cJ\\x41\\u0042", u"\\/\\.\\*\\+\\?\\(\\)\\[\\]\\{\\}\\|\\^\\-",
                            u"[]", u"[^]", u"[\\b]", u"[-a]", u"[a-]", u"[a-c-e]", u"[\\d-]", u"a{0}", u"a{2,}", u"a{2,3}?",
                            u"\\1(a)", u"(a)\\1", u"", u"a||b", u"(?:)", u"a{99999999999}"})
    if (compile_txt(m) != "OK") {
      std::printf("    refusé à tort : %s -> %s\n", u8(m).c_str(), compile_txt(m).c_str());
      CHECK(false);
    }
}

// LES EXTENSIONS DE L'ANNEXE B (ES2015 B.1.4), LICITES par ES5.1 §16 (décision
// du contrôleur) : les 13 motifs que la grammaire stricte refusait et que les
// navigateurs acceptent, et leur sens -- lu sur le programme.
TEST(web_js_regex_accepts_the_annex_b_extensions) {
  for (const char16_t* m : {u"(?=a)*", u"[\\1]", u"[\\B]", u"\\$", u"\\01", u"\\2(a)", u"\\c", u"\\k", u"\\u12",
                            u"\\x4", u"]", u"a{", u"{", u"}", u"a{,2}", u"a{1", u"\\8", u"\\_", u"\\a", u"[\\d-z]",
                            u"[a-\\w]", u"(?!a){2}", u"\\c1", u"[\\c_]", u"(a)\\2"})
    if (compile_txt(m) != "OK") {
      std::printf("    refusé à tort : %s -> %s\n", u8(m).c_str(), compile_txt(m).c_str());
      CHECK(false);
    }
  CHECK_EQ(dis(u"\\$"), std::string("0 Char $\n1 Match\n"));                      // IdentityEscape : tout sauf `c`
  CHECK_EQ(dis(u"\\2(a)"), std::string("0 Char \\u0002\n1 Save 2\n2 Char a\n3 Save 3\n4 Match\n"));   // UN groupe : octal
  CHECK_EQ(dis(u"\\08"), std::string("0 Char \\u0000\n1 Char 8\n2 Match\n"));
  CHECK_EQ(dis(u"\\8"), std::string("0 Char 8\n1 Match\n"));
  CHECK_EQ(dis(u"[\\1\\B]"), std::string("0 Class [\\u0001B]\n1 Match\n"));          // dans une classe : jamais une rétro-référence
  CHECK_EQ(dis(u"[\\d-z]"), std::string("0 Class [\\u002D0-9z]\n1 Match\n"));          // ensemble - caractère : l'UNION et `-`
  CHECK_EQ(dis(u"\\c"), std::string("0 Char \\u005C\n1 Char c\n2 Match\n"));          // `\c` sans lettre : un `\` littéral
  CHECK_EQ(dis(u"\\x4"), std::string("0 Char x\n1 Char 4\n2 Match\n"));
  CHECK_EQ(dis(u"a{,2}"), std::string("0 Char a\n1 Char {\n2 Char ,\n3 Char 2\n4 Char }\n5 Match\n"));
  CHECK_EQ(dis(u"]}"), std::string("0 Char \\u005D\n1 Char }\n2 Match\n"));
}

// Ce que MÊME l'annexe B refuse : chacun est une SyntaxError NOMMÉE -- jamais un
// plantage, jamais un motif « au mieux ».
TEST(web_js_regex_refuses_by_name_what_even_annex_b_refuses) {
  for (const char16_t* m : {u"(", u")", u"a)", u"[", u"[a", u"*", u"+a", u"?", u"a**", u"a+*", u"^*", u"$+",
                            u"\\b*", u"(?<a)", u"(?a)", u"\\", u"a{2,1}", u"[b-a]", u"{2}", u"a{1}{2}"})
    if (compile_txt(m).rfind("SyntaxError: ", 0) != 0) {
      std::printf("    accepté à tort : %s\n", utf8(m).c_str());
      CHECK(false);
    }
  CHECK_EQ(compile_txt(u"a{2,1}"), std::string("SyntaxError: quantificateur à l'envers ({n,m} avec m < n) (position 6)"));
  CHECK_EQ(compile_txt(u"[b-a]"), std::string("SyntaxError: plage de classe à l'envers (position 4)"));
  CHECK_EQ(compile_txt(u"{2}"), std::string("SyntaxError: quantificateur sans rien à répéter (position 0)"));
}

// (Le nom ne dit rien de `i` : refusé en R1, accepté dès R3 -- ce cas n'assère
// rien sur lui, il ne fige donc aucun refus temporaire.)
TEST(web_js_regex_unknown_or_repeated_flags_are_refused_by_name) {
  CHECK_EQ(compile_txt(u"a", u"gm"), std::string("OK"));
  CHECK_EQ(compile_txt(u"a", u"u"), std::string("SyntaxError: drapeau inconnu `u`"));
  CHECK_EQ(compile_txt(u"a", u"y").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(compile_txt(u"a", u"s").rfind("SyntaxError", 0), 0u);
  CHECK_EQ(compile_txt(u"a", u"gg"), std::string("SyntaxError: drapeau `g` répété"));
}

// D.2 m20 : ClassEscape n'est PAS AtomEscape, et une classe est un ENSEMBLE.
TEST(web_js_regex_a_class_is_a_set_and_its_escapes_are_class_escapes) {
  CHECK_EQ(dis(u"[\\b]"), std::string("0 Class [\\u0008]\n1 Match\n"));
  CHECK_EQ(dis(u"\\b"), std::string("0 WordB\n1 Match\n"));
  CHECK_EQ(dis(u"[]"), std::string("0 Class []\n1 Match\n"));
  CHECK_EQ(dis(u"[^]"), std::string("0 Class ^[]\n1 Match\n"));
  CHECK_EQ(dis(u"[c-ea-bx]"), dis(u"[xa-e]"));          // l'ordre des membres n'a aucun effet
  CHECK_EQ(dis(u"[\\d_x-z]"), std::string("0 Class [0-9_x-z]\n1 Match\n"));
}

TEST(web_js_regex_the_program_has_the_documented_shape) {
  CHECK_EQ(dis(u"a|b|c"), std::string("0 Split 3\n1 Char a\n2 Jump 7\n3 Split 6\n4 Char b\n5 Jump 7\n6 Char c\n7 Match\n"));
  CHECK_EQ(dis(u"(ab){2,}?"),
           std::string("0 RepeatInit q0{2,inf}?\n1 RepeatStart q0{2,inf}? 8\n2 RepeatEnter q0{2,inf}?\n3 Save 2\n4 Char a\n"
                       "5 Char b\n6 Save 3\n7 RepeatEnd q0{2,inf}? 1\n8 Match\n"));
  CHECK_EQ(dis(u"(?=(a))\\1"), std::string("0 LookStart = 5\n1 Save 2\n2 Char a\n3 Save 3\n4 LookEnd\n5 Backref 1\n6 Match\n"));
  CHECK_EQ(dis(u"(?!a)b"), std::string("0 LookStart ! 3\n1 Char a\n2 LookEnd\n3 Char b\n4 Match\n"));
  CHECK_EQ(dis(u"^.+?$"), std::string("0 Bol\n1 RepeatChar q0{1,inf}?\n2 Any\n3 Eol\n4 Match\n"));
}

// §11.3 : {n,m} N'EST PAS DÉPLIÉ -- le programme reste en O(taille du motif).
TEST(web_js_regex_a_bounded_quantifier_is_not_unfolded) {
  CHECK_EQ(dis(u"a{1,1000000}"), std::string("0 RepeatChar q0{1,1000000}\n1 Char a\n2 Match\n"));
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  REQUIRE(regex_compile(u"(ab|c){2,1000000}", u"", in, p, err) == RegexCompil::Ok);
  CHECK(p.code.size() < 16);
  CHECK(p.octets() < 4096);
}

// §11.3 : LA TAILLE AVANT TOUTE ANALYSE. ⚠️ 100 000 `(` sont refusées par la
// TAILLE, pas par la profondeur : le cas de la spec ne prouve PAS la seconde
// borne -- d'où le cas suivant, sous la taille.
TEST(web_js_regex_the_pattern_size_is_bounded_before_parsing) {
  CHECK_EQ(compile_txt(std::u16string(kMaxPatternBytes, u'a')), std::string("OK"));
  CHECK_EQ(compile_txt(std::u16string(kMaxPatternBytes + 1, u'a')), std::string("SyntaxError: motif trop long (65536 unités au plus)"));
  CHECK_EQ(compile_txt(std::u16string(100000, u'(')), std::string("SyntaxError: motif trop long (65536 unités au plus)"));
}

// §11.3 : LA PROFONDEUR, la MÊME borne que l'analyseur de script (kMaxNestingDepth).
// Sous ASan Debug, 256 niveaux de descente tiennent ; 60 000 `(` (sous la taille)
// sont refusés au 257e -- jamais un SIGSEGV.
TEST(web_js_regex_the_group_depth_is_bounded) {
  const std::u16string ok = std::u16string(kMaxNestingDepth, u'(') + u"a" + std::u16string(kMaxNestingDepth, u')');
  CHECK_EQ(compile_txt(ok), std::string("OK"));
  const std::u16string trop = std::u16string(kMaxNestingDepth + 1, u'(') + u"a" + std::u16string(kMaxNestingDepth + 1, u')');
  CHECK_EQ(compile_txt(trop), std::string("SyntaxError: imbrication de groupes trop profonde (256 niveaux au plus) (position 256)"));
  CHECK_EQ(compile_txt(std::u16string(60000, u'(')).rfind("SyntaxError: imbrication", 0), 0u);
  std::u16string mele;
  for (int i = 0; i < 100; ++i) mele += u"(?:(?=(";
  CHECK_EQ(compile_txt(mele).rfind("SyntaxError: imbrication", 0), 0u);   // 300 niveaux, de trois sortes
}

TEST(web_js_regex_the_source_escapes_slashes_and_line_terminators) {
  auto src = [](std::u16string_view m) {
    Interrupt in; RegexProgram p; std::u16string e;
    return regex_compile(m, u"", in, p, e) == RegexCompil::Ok ? u8(p.source) : "ERREUR";
  };
  CHECK_EQ(src(u""), std::string("(?:)"));
  CHECK_EQ(src(u"/"), std::string("\\/"));
  CHECK_EQ(src(u"a\\/b"), std::string("a\\/b"));
  CHECK_EQ(src(u"[/]"), std::string("[/]"));
  CHECK_EQ(src(u"a\nb"), std::string("a\\nb"));
  CHECK_EQ(src(u"a\\\nb"), std::string("a\\nb"));
}

TEST(web_js_regex_compilation_yields_to_a_stop) {
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  RegexProgram p;
  std::u16string err;
  CHECK(regex_compile(std::u16string(60000, u'a'), u"", in, p, err) == RegexCompil::Interrompue);
  CHECK(appels >= 2);
}

// Revue R1, passe 1 : la saturation d'un nombre de quantificateur est MONOTONE.
// 10995116277759 dépasse 2^40 et 1099511627776000 aussi : tous deux saturent au
// même plafond, donc min == max et le motif est licite (Node l'accepte).
TEST(web_js_regex_quantifier_numbers_saturate_monotonically) {
  CHECK_EQ(compile_txt(u"a{10995116277759,1099511627776000}"), std::string("OK"));
  CHECK_EQ(compile_txt(u"a{5,3}").rfind("SyntaxError: quantificateur à l'envers", 0), 0u);
  CHECK_EQ(compile_txt(u"(a)\\99999999999999999999999"), std::string("OK"));   // saturé aussi côté DecimalEscape
}

// UN BANC IMPRIMÉ, PAS UN TEST (revue R1, passe 1) : 32 768 `\s` se compilaient
// en 7,28 s à -O2 (65 536 appels d'est_blanc par `\s`). Aucun seuil : le temps
// est imprimé pour le rapport, le cas ne vérifie que l'acceptation.
TEST(web_js_regex_bench_many_whitespace_escapes) {
  std::u16string m;
  for (int i = 0; i < 32768; ++i) m += u"\\s";
  const auto t0 = std::chrono::steady_clock::now();
  CHECK_EQ(compile_txt(m), std::string("OK"));
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  std::printf("    banc : 32768 x \\s compilent en %lld ms\n", static_cast<long long>(ms));
}
