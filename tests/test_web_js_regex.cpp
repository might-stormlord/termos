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

// LE RÉSULTAT D'UNE RECHERCHE depuis 0, dans la forme de exec : « index|g0|g1… »,
// U pour undefined, « null », ou l'issue nommée (BUDGET, PILE, INTERROMPU).
std::string ex(std::u16string_view motif, std::u16string_view sujet, std::u16string_view drapeaux = u"",
               uint64_t budget = kMaxBacktrackSteps, RegexStats* st = nullptr) {
  Interrupt in;
  RegexProgram p;
  std::u16string err;
  if (regex_compile(motif, drapeaux, in, p, err) != RegexCompil::Ok) return "SyntaxError: " + utf8(err);
  std::vector<int32_t> c;
  switch (regex_search(p, sujet, 0, sujet.size(), in, budget, c, st)) {
    case RegexIssue::PasTrouve: return "null";
    case RegexIssue::BudgetEpuise: return "BUDGET";
    case RegexIssue::PilePleine: return "PILE";
    case RegexIssue::Interrompu: return "INTERROMPU";
    case RegexIssue::Trouve: break;
  }
  std::string r = std::to_string(c[0]);
  for (size_t k = 0; k < c.size(); k += 2)
    r += c[k] < 0 ? std::string("|U") : "|" + u8(sujet.substr(static_cast<size_t>(c[k]), static_cast<size_t>(c[k + 1] - c[k])));
  return r;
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

// ---------------------------------------------------------------- R2 : la machine

// LES SIX POINTS DU §11.2, chacun avec sa forme fausse en commentaire.
TEST(web_js_regex_the_six_points_of_section_11_2) {
  CHECK_EQ(ex(u"(?:(a)|b)+", u"ab"), std::string("0|ab|U"));               // 1 : sinon "a"
  CHECK_EQ(ex(u"(z)((a+)?(b+)?(c))*", u"zaacbbbcac"), std::string("0|zaacbbbcac|z|ac|a|U|c"));   // 1 : sinon "bbb"
  CHECK_EQ(ex(u"(a*)*", u"b"), std::string("0||U"));                        // 2 : sinon une boucle
  CHECK_EQ(ex(u"(a*)b\\1+", u"baaaac"), std::string("0|b|"));               // 2
  CHECK_EQ(ex(u"a|ab", u"abc"), std::string("0|a"));                         // 3 : sinon "ab"
  CHECK_EQ(ex(u"((a)|(ab))((c)|(bc))", u"abc"), std::string("0|abc|a|a|U|bc|U|bc"));
  CHECK_EQ(ex(u"\\1(a)", u"aa"), std::string("0|a|a"));                     // 4 : sinon null
  CHECK_EQ(ex(u"(a)|\\1b", u"b"), std::string("0|b|U"));
  CHECK_EQ(ex(u"(?=(a))", u"a"), std::string("0||a"));                      // 5 : (?= garde ses captures
  CHECK_EQ(ex(u"(?!(a))b", u"b"), std::string("0|b|U"));                    // 5 : (?! les annule
  CHECK_EQ(ex(u"(?=(a|ab))\\1c", u"abc"), std::string("null"));             // 6 : sinon 0|abc|ab
  CHECK_EQ(ex(u"(?:(?=(a))ax|a)", u"ab"), std::string("0|a|U"));            // 6 : le JOURNAL survit à la troncature
}

// Les exemples d'ES5.1 §15.10.2, rejoués tels que la norme les écrit.
TEST(web_js_regex_the_examples_of_es51_15_10_2) {
  CHECK_EQ(ex(u"a[a-z]{2,4}", u"abcdefghi"), std::string("0|abcde"));
  CHECK_EQ(ex(u"a[a-z]{2,4}?", u"abcdefghi"), std::string("0|abc"));
  CHECK_EQ(ex(u"(aa|aabaac|ba|b|c)*", u"aabaac"), std::string("0|aaba|ba"));
  CHECK_EQ(ex(u"(?=(a+))", u"baaabac"), std::string("1||aaa"));
  CHECK_EQ(ex(u"(?=(a+))a*b\\1", u"baaabac"), std::string("3|aba|a"));
  CHECK_EQ(ex(u"(.*?)a(?!(a+)b\\2c)\\2(.*)", u"baaabaac"), std::string("0|baaabaac|ba|U|abaac"));
  CHECK_EQ(ex(u"^(a+)\\1*,\\1+$", u"aaaaaaaaaa,aaaaaaaaaaaaaaa"), std::string("0|aaaaaaaaaa,aaaaaaaaaaaaaaa|aaaaa"));
}

TEST(web_js_regex_assertions_classes_and_escapes_match_as_es51_says) {
  CHECK_EQ(ex(u"[]", u"a"), std::string("null"));                           // [] ne matche RIEN
  CHECK_EQ(ex(u"[^]", u"\n"), std::string("0|\\u000a"));                    // [^] matche TOUT
  CHECK_EQ(ex(u".", u"\n"), std::string("null"));
  CHECK_EQ(ex(u"a.c", u"a\u2028c"), std::string("null"));
  CHECK_EQ(ex(u"[\\b]", u"x\by"), std::string("1|\\u0008"));                // \b dans une classe : U+0008
  CHECK_EQ(ex(u"\\bfoo\\b", u"a foo b"), std::string("2|foo"));
  CHECK_EQ(ex(u"\\Bo\\B", u"foo"), std::string("1|o"));
  CHECK_EQ(ex(u"^b", u"a\nb"), std::string("null"));
  CHECK_EQ(ex(u"^b", u"a\nb", u"m"), std::string("2|b"));
  CHECK_EQ(ex(u"a$", u"a\nb", u"m"), std::string("0|a"));
  CHECK_EQ(ex(u"\\s+", u"a \u00a0\ufeff\u2029b"), std::string("1| \\u00a0\\ufeff\\u2029"));   // \s = est_blanc
  CHECK_EQ(ex(u"\\s", u"\u180e"), std::string("null"));                     // U+180E : pas un blanc (Unicode 3)
  CHECK_EQ(ex(u"\\S", u" \u3000x"), std::string("2|x"));
  CHECK_EQ(ex(u"\\x41\\u0042\\cA\\0", std::u16string(u"AB\u0001") + std::u16string(1, u'\0')), std::string("0|AB\\u0001\\u0000"));
  CHECK_EQ(ex(u"[a-c-e]", u"-"), std::string("0|-"));
  CHECK_EQ(ex(u"(a){0}b", u"ab"), std::string("1|b|U"));
  CHECK_EQ(ex(u"(a{0,2}){2,3}b", u"aaab"), std::string("0|aaab|a"));
  CHECK_EQ(ex(u"(?:a|())*b", u"aab"), std::string("0|aab|U"));
  CHECK_EQ(ex(u"(()|a)+b", u"ab"), std::string("0|ab|a|U"));
  CHECK_EQ(ex(u"(a?)??b", u"ab"), std::string("0|ab|a"));
  CHECK_EQ(ex(u"^(?:(a)|(b))+$", u"ab"), std::string("0|ab|U|b"));
  CHECK_EQ(ex(u"a*ab", u"aaab"), std::string("0|aaab"));                   // une course RENDUE caractère par caractère
  CHECK_EQ(ex(u"a{2,4}?b", u"aaaaab"), std::string("1|aaaab"));            // une course paresseuse PROLONGÉE
}

// L'ANNEXE B À L'APPARIEMENT (décision du contrôleur) : rejoué contre Node.
TEST(web_js_regex_annex_b_extensions_match_as_browsers_do) {
  CHECK_EQ(ex(u"\\$\\{(\\w+)\\}", u"${ab}"), std::string("0|${ab}|ab"));
  CHECK_EQ(ex(u"\\2(a)", u"\u0002a"), std::string("0|\\u0002a|a"));
  CHECK_EQ(ex(u"(a)\\2", u"a\u0002"), std::string("0|a\\u0002|a"));         // \2 > 1 groupe : octal
  CHECK_EQ(ex(u"\\10(a)", u"\u0008a"), std::string("0|\\u0008a|a"));         // \10 : octal 10 = U+0008
  CHECK_EQ(ex(u"\\377", u"\u00ff"), std::string("0|\\u00ff"));
  CHECK_EQ(ex(u"[\\c1]", u"\u0011"), std::string("0|\\u0011"));
  CHECK_EQ(ex(u"\\c", u"\\c"), std::string("0|\\c"));
  CHECK_EQ(ex(u"\\u12", u"u12"), std::string("0|u12"));
  CHECK_EQ(ex(u"a{", u"a{"), std::string("0|a{"));
  CHECK_EQ(ex(u"[\\d-z]", u"-"), std::string("0|-"));
  CHECK_EQ(ex(u"[\\d-z]", u"y"), std::string("null"));
  CHECK_EQ(ex(u"(?=a)*", u"b"), std::string("0|"));
  CHECK_EQ(ex(u"(?=(a))+a", u"a"), std::string("0|a|a"));
  CHECK_EQ(ex(u"(?!a){2}b", u"b"), std::string("0|b"));
}

// §11.4 : DEUX bornes, NOMMÉES. La main est rendue -- jamais un « pas trouvé ».
TEST(web_js_regex_catastrophic_backtracking_hits_a_named_budget) {
  CHECK_EQ(ex(u"(a*)*b", std::u16string(30, u'a'), u"", 200000), std::string("BUDGET"));
  CHECK_EQ(ex(u"(a+)+b", std::u16string(30, u'a'), u"", 200000), std::string("BUDGET"));
  // Le budget est PARTAGÉ par toutes les positions : ici chaque position est bon marché
  // (<= 2000 pas), c'est leur SOMME (~2 M) qui dépasse -- la réinitialiser à chaque départ rendrait "null".
  CHECK_EQ(ex(u"a*b", std::u16string(2000, u'a'), u"", 100000), std::string("BUDGET"));
  CHECK_EQ(ex(u"(a+)+b", std::u16string(12, u'a') + u"b"), std::string("0|aaaaaaaaaaaab|aaaaaaaaaaaa"));
}

TEST(web_js_regex_the_backtrack_stack_is_bounded_and_a_run_takes_one_entry) {
  RegexStats st;
  CHECK_EQ(ex(u"(a|b)*", std::u16string(300000, u'a'), u"", kMaxBacktrackSteps, &st), std::string("PILE"));
  CHECK(st.pile_max == kMaxBacktrackDepth);
  RegexStats course;
  const std::u16string grand(Str::kMaxLength, u'x');
  CHECK_EQ(ex(u".*$", grand, u"", kMaxBacktrackSteps, &course).substr(0, 2), std::string("0|"));
  CHECK(course.pile_max <= 1);                                             // UNE entrée pour 8 Mi unités
}

TEST(web_js_regex_matching_yields_to_a_stop_and_replays_from_scratch) {
  Interrupt in0;
  RegexProgram p;
  std::u16string err;
  REQUIRE(regex_compile(u"(a+)+c|a", u"", in0, p, err) == RegexCompil::Ok);
  const std::u16string s = std::u16string(18, u'a') + u"b";
  std::vector<int32_t> c(4, 7);
  int appels = 0;
  Interrupt in([&] { return ++appels == 2; });
  CHECK(regex_search(p, s, 0, s.size(), in, kMaxBacktrackSteps, c, nullptr) == RegexIssue::Interrompu);
  CHECK(c[0] == 7 && c[1] == 7);                                          // RIEN écrit (§11.5)
  Interrupt suite;
  REQUIRE(regex_search(p, s, 0, s.size(), suite, kMaxBacktrackSteps, c, nullptr) == RegexIssue::Trouve);
  CHECK(c[0] == 0 && c[1] == 1);
}

// Exactitude de l'imbrication et de l'alternance (?!/(?= sur 200 niveaux (< kMaxNestingDepth).
// Ce cas ne prouve PAS l'absence de récursion native : 200 cadres ne débordent aucune pile.
TEST(web_js_regex_200_nested_lookaheads_match_as_node_does) {
  std::u16string m, fin;
  for (int k = 0; k < 200; ++k) { m += u"(?="; fin += u")"; }
  CHECK_EQ(ex(m + u"(a)" + fin, u"a"), std::string("0||a"));
  // (?!(?=(?!…b))) alterné, rejoué contre Node : sur "a", la réussite suit la période 4
  // (1 et 2 niveaux : vrai ; 3 et 4 : faux ; 5 et 6 : vrai…) ; 198 niveaux -> 198 mod 4 = 2 : vrai.
  std::u16string neg, fin2;
  for (int k = 0; k < 198; ++k) { neg += (k % 2 == 0) ? u"(?!" : u"(?="; fin2 += u")"; }
  CHECK_EQ(ex(neg + u"b" + fin2, u"a"), std::string("0|"));
  CHECK_EQ(ex(neg + u"b" + fin2 + u"a", u"a"), std::string("0|a"));
}

// ---------------------------------------------------------------- R3 : la casse

TEST(web_js_regex_ignore_case_uses_canonicalize_and_its_two_clauses) {
  CHECK_EQ(ex(u"\u00e9", u"\u00c9", u"i"), std::string("0|\\u00c9"));
  CHECK_EQ(ex(u"k", u"\u212a", u"i"), std::string("null"));                // Kelvin : étape 5
  CHECK_EQ(ex(u"\u212a", u"k", u"i"), std::string("null"));
  CHECK_EQ(ex(u"s", u"\u017f", u"i"), std::string("null"));                // ſ : étape 5
  CHECK_EQ(ex(u"\u0131", u"I", u"i"), std::string("null"));                // ı : étape 5
  CHECK_EQ(ex(u"\u0130", u"i", u"i"), std::string("null"));                // İ : sa majuscule est elle-même
  CHECK_EQ(ex(u"i", u"\u0130", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u0130", u"\u0130", u"i"), std::string("0|\\u0130"));
  CHECK_EQ(ex(u"\u00df", u"SS", u"i"), std::string("null"));                // étape 3 : SS fait deux unités
  CHECK_EQ(ex(u"ss", u"\u00df", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u1e9e", u"\u00df", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\u00df", u"\u00df", u"i"), std::string("0|\\u00df"));
  CHECK_EQ(ex(u"\u00b5", u"\u039c", u"i"), std::string("0|\\u039c"));       // µ -> Μ (>= 128 des deux côtés)
  CHECK_EQ(ex(u"\u01c4", u"\u01c5", u"i"), std::string("0|\\u01c5"));
}

// D.2 m19 : sous i, une classe matche si UN de ses membres a la même forme
// canonique -- et [^…] est le complément de CETTE fermeture.
TEST(web_js_regex_ignore_case_classes_and_backreferences) {
  CHECK_EQ(ex(u"[^a]", u"A", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[^\\W]", u"i", u"i"), std::string("0|i"));                // la NOTE de §15.10.2.8
  CHECK_EQ(ex(u"[^\\W]", u"s", u"i"), std::string("0|s"));
  CHECK_EQ(ex(u"[a-z]", u"\u017f", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[a-z]", u"\u212a", u"i"), std::string("null"));
  CHECK_EQ(ex(u"\\w", u"\u017f", u"i"), std::string("null"));
  CHECK_EQ(ex(u"[E-F]", u"e", u"i"), std::string("0|e"));                  // NOTE 2 de §15.10.2.16
  CHECK_EQ(ex(u"[E-f]", u"[", u"i"), std::string("0|["));
  CHECK_EQ(ex(u"[\u03c3]", u"\u03a3", u"i"), std::string("0|\\u03a3"));
  CHECK_EQ(ex(u"\u03c3", u"\u03c2", u"i"), std::string("0|\\u03c2"));       // ς et σ ont la même majuscule
  CHECK_EQ(ex(u"[^\u01c5]", u"\u01c6", u"i"), std::string("null"));
  CHECK_EQ(ex(u"(a)\\1", u"aA", u"i"), std::string("0|aA|a"));             // la rétro-référence canonicalise
  CHECK_EQ(ex(u"(\u00e9)\\1", u"\u00e9\u00c9", u"i"), std::string("0|\\u00e9\\u00c9|\\u00e9"));
  CHECK_EQ(ex(u"(a)\\1", u"aA"), std::string("null"));                     // sans i : à l'unité
}

// L'O6 DU SATELLITE : -Wswitch garantit une BRANCHE par instruction, pas qu'elle
// soit ÉMISE ni EXÉCUTÉE. Chaque RxOp doit être atteinte par ce corpus, NOMMÉE sinon.
TEST(web_js_regex_every_instruction_is_reached) {
  RegexStats st;
  const std::pair<const char16_t*, const char16_t*> corpus[] = {
    {u"a|b", u"a"}, {u"a|b", u"b"}, {u"[a-c]", u"b"}, {u".", u"x"}, {u"^a$", u"a"}, {u"\\bx\\B", u"xy"}, {u"(a)\\1", u"aa"},
    {u"(?:ab)+", u"abab"}, {u"a*?b", u"aab"}, {u"(?=a)a", u"a"}, {u"(?!b)a", u"a"},
  };
  for (const auto& [m, s] : corpus) (void)ex(m, s, u"", kMaxBacktrackSteps, &st);
  (void)ex(u"k", u"K", u"i", kMaxBacktrackSteps, &st);                    // CharCI (R3)
  static const char* const kNoms[] = {"Char", "CharCI", "Any", "Class", "Bol", "Eol", "WordB", "NotWordB",
                                      "Backref", "Split", "Jump", "Save", "RepeatInit", "RepeatStart",
                                      "RepeatEnter", "RepeatEnd", "RepeatChar", "LookStart", "LookEnd", "Match"};
  static_assert(std::size(kNoms) == kRxOpCount);
  for (size_t i = 0; i < kRxOpCount; ++i)
    if (st.ops[i] == 0) {
      std::printf("    instruction jamais atteinte : %s\n", kNoms[i]);
      CHECK(false);
    }
}
