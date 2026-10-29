// src/web/js/regex/regex_compile.cpp -- DU MOTIF AU PROGRAMME (§11.2-§11.3, tâche R1).
// Descente RÉCURSIVE sur les seuls groupes, bornée À L'ENTRÉE par kMaxNestingDepth ;
// tout le reste (alternatives, termes, classes) est lu par des BOUCLES.
#include <algorithm>
#include <string>
#include "web/js/bornes.hpp"
#include "web/js/number.hpp"
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

std::u16string ascii16(const std::string& s) { return std::u16string(s.begin(), s.end()); }
// Plafond des nombres lus dans un motif ({n,m}, \n) : n <= 2^40 donc n*10+9 ne déborde
// jamais. ⚠️ MONOTONE (min) : « si n < plafond alors n*10+d » gelait n au premier
// dépassement et faisait de {10995116277759,1099511627776000} un « m < n ».
constexpr uint64_t kPlafondNombre = uint64_t(1) << 40;
bool est_chiffre(int c) { return c >= u'0' && c <= u'9'; }
int valeur_hexa(int c) {
  if (c >= u'0' && c <= u'9') return c - u'0';
  if (c >= u'a' && c <= u'f') return c - u'a' + 10;
  if (c >= u'A' && c <= u'F') return c - u'A' + 10;
  return -1;
}

// Les ensembles des échappements de classe (§15.10.2.12), en plages triées.
// \s : WhiteSpace ∪ LineTerminator -- est_blanc() de number.hpp, la MÊME
// définition que trim() et ToNumber (une seule liste dans le moteur). Le parcours
// des 65 536 unités est fait UNE SEULE FOIS : 32 768 `\s` coûtaient 7,28 s à -O2
// (revue R1, passe 1). ⚠️ STATIQUE LOCALE de fonction, jamais une globale : aucun
// constructeur global dans src/web/ (nm : pas de _GLOBAL__sub_I_).
const std::vector<RxPlage>& plages_des_blancs() {
  static const std::vector<RxPlage> blancs = [] {
    std::vector<RxPlage> v;
    for (uint32_t c = 0; c <= 0xFFFF; ++c) {
      if (!est_blanc(static_cast<char16_t>(c))) continue;
      if (!v.empty() && v.back().fin + 1u == c) v.back().fin = static_cast<char16_t>(c);
      else v.push_back({static_cast<char16_t>(c), static_cast<char16_t>(c)});
    }
    return v;
  }();
  return blancs;
}

void plages_de(char16_t e, std::vector<RxPlage>& out) {
  std::vector<RxPlage> locale;
  const char16_t m = static_cast<char16_t>(e | 0x20);   // d, s, w
  if (m == u'd') locale = {{u'0', u'9'}};
  else if (m == u'w') locale = {{u'0', u'9'}, {u'A', u'Z'}, {u'_', u'_'}, {u'a', u'z'}};
  const std::vector<RxPlage>& base = m == u's' ? plages_des_blancs() : locale;
  if (e == m) { out.insert(out.end(), base.begin(), base.end()); return; }
  uint32_t d = 0;                                     // \D \S \W : le COMPLÉMENT
  for (const RxPlage& p : base) {
    if (p.debut > d) out.push_back({static_cast<char16_t>(d), static_cast<char16_t>(p.debut - 1)});
    d = p.fin + 1u;
  }
  if (d <= 0xFFFF) out.push_back({static_cast<char16_t>(d), u'\xFFFF'});
}

// L'EXTENSION DE L'ANNEXE B (ES2015 B.1.4), LICITE en ES5.1 : « An implementation
// may extend program syntax and regular expression pattern or flag syntax » (ES5.1
// §16, et §2). Décision du contrôleur, 29 octobre 2026 : le web réel écrit `\$`,
// `/{/`, `/]/`, `\1` sans groupe, et tous les navigateurs l'acceptent. Ce n'est
// PAS un écart (§20.1) : c'est une extension DÉCLARÉE (§20, ajoutée en 17b).
// Les points d'extension sont marqués « ANNEXE B » ci-dessous ; tout le reste
// est la grammaire d'ES5.1 §15.10.1.

// NcapturingParens AVANT l'analyse : `\2` est une rétro-référence ssi le motif
// ENTIER a au moins deux groupes (annexe B : sinon un échappement octal), et le
// groupe peut venir APRÈS (`\1(a)`). Une passe qui saute échappements et classes.
uint32_t compter_groupes(std::u16string_view m) {
  uint32_t n = 0;
  bool classe = false;
  for (size_t i = 0; i < m.size(); ++i) {
    const char16_t c = m[i];
    if (c == u'\\') { ++i; continue; }
    if (classe) { if (c == u']') classe = false; continue; }
    if (c == u'[') classe = true;
    else if (c == u'(' && !(i + 1 < m.size() && m[i + 1] == u'?')) ++n;
  }
  return n;
}

class AnalyseMotif {
 public:
  AnalyseMotif(std::u16string_view m, Interrupt& in, RegexProgram& p, std::u16string& err)
      : m_(m), in_(in), p_(p), err_(err) {}
  [[nodiscard]] RegexCompil programme();

 private:
  [[nodiscard]] int ch(size_t k = 0) const { return i_ + k < m_.size() ? m_[i_ + k] : -1; }
  void avancer(size_t n = 1) {
    i_ += n;
    in_.poll();   // UN POLL PAR APPEL (§15.1, boucle n° 4), pas par unité : avancer(n) saute n unités d'un coup
    if (in_.stopped()) interrompu_ = true;
  }
  bool echouer(const std::u16string& raison) {
    if (err_.empty()) err_ = raison + u" (position " + ascii16(std::to_string(i_)) + u")";
    return false;
  }
  [[nodiscard]] bool ok() const { return err_.empty() && !interrompu_; }
  uint32_t ici() const { return static_cast<uint32_t>(p_.code.size()); }
  void emettre(RxOp op, uint32_t a = 0, int32_t b = 0) { p_.code.push_back({op, a, b}); }
  // UN CARACTÈRE. R3 y ajoute la branche CharCI du drapeau i.
  void emettre_caractere(char16_t u) { emettre(RxOp::Char, u); }

  bool disjonction();
  bool alternative();
  bool terme();
  // L'atome ; `simple` : une seule instruction à un caractère (course possible) ;
  // `assertion` : non quantifiable (^ $ \b \B -- ANNEXE B : (?= et (?! le sont).
  bool atome(bool& simple, bool& assertion);
  bool echappement(bool& simple, bool& assertion);
  bool classe();
  // CharacterEscape (§15.10.2.10, ANNEXE B comprise), ch(0) est l'unité qui suit
  // le `\`. `classe` : dans une classe, `\c` admet aussi un chiffre et `_`.
  bool echappement_caractere(char16_t& out, bool classe);
  // LegacyOctalEscapeSequence (ANNEXE B) : ch(0) est un chiffre octal.
  char16_t octal_herite();
  // `{n}`, `{n,}`, `{n,m}` À PARTIR de ch(0) == '{', SANS consommer : la longueur,
  // ou 0 si ce n'est pas un quantificateur (ANNEXE B : alors `{` est littéral).
  size_t quantificateur_en_accolades(uint64_t& mn, uint64_t& mx) const;
  bool quantificateur(uint32_t debut, bool simple, uint32_t paren_index);

  std::u16string_view m_;
  size_t i_ = 0;
  Interrupt& in_;
  RegexProgram& p_;
  std::u16string& err_;
  bool interrompu_ = false;
  size_t profondeur_ = 0;
  uint32_t groupes_ = 0;
  uint32_t total_groupes_ = 0;   // compter_groupes(), AVANT l'analyse
};

size_t AnalyseMotif::quantificateur_en_accolades(uint64_t& mn, uint64_t& mx) const {
  size_t k = 1;
  auto nombre = [&](uint64_t& n) {
    if (!est_chiffre(ch(k))) return false;
    n = 0;
    while (est_chiffre(ch(k))) {
      n = std::min<uint64_t>(n * 10 + static_cast<uint64_t>(ch(k) - u'0'), kPlafondNombre);   // SATURÉ, MONOTONE
      ++k;
    }
    return true;
  };
  if (!nombre(mn)) return 0;
  mx = mn;
  if (ch(k) == u',') {
    ++k;
    mx = kRxInfini;
    if (est_chiffre(ch(k))) nombre(mx);
  }
  return ch(k) == u'}' ? k + 1 : 0;
}

char16_t AnalyseMotif::octal_herite() {
  auto oct = [](int c) { return c >= u'0' && c <= u'7'; };
  uint32_t v = static_cast<uint32_t>(ch() - u'0');
  avancer();
  if (oct(ch())) {
    const bool trois = v <= 3;
    v = v * 8 + static_cast<uint32_t>(ch() - u'0');
    avancer();
    if (trois && oct(ch())) { v = v * 8 + static_cast<uint32_t>(ch() - u'0'); avancer(); }
  }
  return static_cast<char16_t>(v);   // au plus \377 = 255
}

bool AnalyseMotif::disjonction() {
  std::vector<uint32_t> sauts;
  uint32_t branche = ici();
  if (!alternative()) return false;
  while (ch() == u'|') {
    avancer();
    // Split DEVANT la branche déjà émise (sauts relatifs : elle se décale sans
    // relogement), Jump vers la fin derrière elle.
    p_.code.insert(p_.code.begin() + branche, RxInstr{RxOp::Split, 0, 0});
    sauts.push_back(ici());
    emettre(RxOp::Jump);
    p_.code[branche].b = static_cast<int32_t>(ici() - branche);
    branche = ici();
    if (!alternative()) return false;
  }
  for (uint32_t s : sauts) p_.code[s].b = static_cast<int32_t>(ici() - s);
  return true;
}

bool AnalyseMotif::alternative() {
  while (ok() && ch() >= 0 && ch() != u'|' && ch() != u')')
    if (!terme()) return false;
  return ok();
}

bool AnalyseMotif::terme() {
  const uint32_t debut = ici();
  const uint32_t paren_index = groupes_;
  bool simple = false, assertion = false;
  if (!atome(simple, assertion)) return false;
  const int c = ch();
  uint64_t mn = 0, mx = 0;
  // ANNEXE B : un `{` qui ne forme pas un quantificateur n'en est pas un (il sera
  // l'atome littéral suivant).
  if (c != u'*' && c != u'+' && c != u'?' && !(c == u'{' && quantificateur_en_accolades(mn, mx) > 0)) return true;
  if (assertion) return echouer(u"une assertion ne se répète pas");
  return quantificateur(debut, simple, paren_index);
}

bool AnalyseMotif::quantificateur(uint32_t debut, bool simple, uint32_t paren_index) {
  uint64_t mn = 0, mx = kRxInfini;
  const int c = ch();
  if (c == u'*') { avancer(); }
  else if (c == u'+') { mn = 1; avancer(); }
  else if (c == u'?') { mx = 1; avancer(); }
  else {
    avancer(quantificateur_en_accolades(mn, mx));   // terme() a vérifié qu'il en est un
    if (mx != kRxInfini && mx < mn) return echouer(u"quantificateur à l'envers ({n,m} avec m < n)");   // §15.10.2.5
  }
  bool gourmand = true;
  if (ch() == u'?') { gourmand = false; avancer(); }
  RxQuant q;
  // Saturés SOUS kRxInfini : un {n} plus grand que tout sujet (Str::kMaxLength) ne
  // change aucun résultat, et le budget de pas borne ce qu'il coûterait.
  q.min = static_cast<uint32_t>(std::min<uint64_t>(mn, kRxInfini - 1));
  q.max = mx == kRxInfini ? kRxInfini : static_cast<uint32_t>(std::min<uint64_t>(mx, kRxInfini - 1));
  q.gourmand = gourmand;
  const uint32_t iq = static_cast<uint32_t>(p_.quants.size());
  if (simple) {
    // UNE COURSE : [RepeatChar q][l'atome] -- aucune capture, aucun registre.
    p_.quants.push_back(q);
    p_.code.insert(p_.code.begin() + debut, RxInstr{RxOp::RepeatChar, iq, 0});
    return true;
  }
  q.compteur = p_.registres++;
  q.position = p_.registres++;
  q.cap_debut = 2 * (paren_index + 1);       // les groupes parenIndex+1 … parenIndex+parenCount
  q.cap_fin = 2 * (groupes_ + 1);
  p_.quants.push_back(q);
  // [RepeatInit][RepeatStart → sortie][RepeatEnter] atome [RepeatEnd → RepeatStart]
  p_.code.insert(p_.code.begin() + debut, {RxInstr{RxOp::RepeatInit, iq, 0}, RxInstr{RxOp::RepeatStart, iq, 0},
                                           RxInstr{RxOp::RepeatEnter, iq, 0}});
  const uint32_t start = debut + 1, fin = ici();
  emettre(RxOp::RepeatEnd, iq, -static_cast<int32_t>(fin - start));
  p_.code[start].b = static_cast<int32_t>(ici() - start);
  return true;
}

bool AnalyseMotif::atome(bool& simple, bool& assertion) {
  const int c = ch();
  switch (c) {
    case u'^': avancer(); emettre(RxOp::Bol); assertion = true; return true;
    case u'$': avancer(); emettre(RxOp::Eol); assertion = true; return true;
    case u'.': avancer(); emettre(RxOp::Any); simple = true; return true;
    case u'[': simple = true; return classe();
    case u'\\': return echappement(simple, assertion);
    case u'(': {
      // ⚠️ LA BORNE DE PROFONDEUR (§11.3) : vérifiée AVANT de descendre.
      if (++profondeur_ > kMaxNestingDepth)
        return echouer(u"imbrication de groupes trop profonde (" + ascii16(std::to_string(kMaxNestingDepth)) +
                       u" niveaux au plus)");
      avancer();
      if (ch() == u'?') {
        const int d = ch(1);
        if (d != u':' && d != u'=' && d != u'!') return echouer(u"`(?` inconnu (seuls `(?:`, `(?=`, `(?!` existent)");
        avancer(2);
        if (d == u':') {
          if (!disjonction()) return false;
        } else {
          const uint32_t look = ici();
          emettre(RxOp::LookStart, d == u'=' ? 1 : 0);
          if (!disjonction()) return false;
          emettre(RxOp::LookEnd);
          p_.code[look].b = static_cast<int32_t>(ici() - look);
          // ANNEXE B (QuantifiableAssertion) : `(?=a)*` est permis -- ni `simple`
          // ni `assertion` : une répétition générale, que le test du vide borne.
        }
      } else {
        const uint32_t k = ++groupes_;
        emettre(RxOp::Save, 2 * k);
        if (!disjonction()) return false;
        emettre(RxOp::Save, 2 * k + 1);
      }
      if (ch() != u')') return ok() ? echouer(u"`(` non fermée") : false;
      avancer();
      --profondeur_;
      return true;
    }
    case u')': return echouer(u"`)` sans `(`");
    case u'*': case u'+': case u'?': return echouer(u"quantificateur sans rien à répéter");
    case u'{': {
      // ANNEXE B (InvalidBracedQuantifier) : `{2}` en tête d'atome reste une
      // erreur ; tout autre `{` est un caractère (ExtendedPatternCharacter).
      uint64_t mn = 0, mx = 0;
      if (quantificateur_en_accolades(mn, mx) > 0) return echouer(u"quantificateur sans rien à répéter");
      avancer();
      emettre_caractere(u'{');
      simple = true;
      return true;
    }
    default:
      avancer();
      emettre_caractere(static_cast<char16_t>(c));
      simple = true;
      return true;
  }
}

bool AnalyseMotif::echappement_caractere(char16_t& out, bool classe) {
  const int c = ch();
  switch (c) {
    case u'f': out = 0x0C; avancer(); return true;
    case u'n': out = 0x0A; avancer(); return true;
    case u'r': out = 0x0D; avancer(); return true;
    case u't': out = 0x09; avancer(); return true;
    case u'v': out = 0x0B; avancer(); return true;
    case u'c': {
      const int l = ch(1);
      const bool lettre = (l >= u'a' && l <= u'z') || (l >= u'A' && l <= u'Z');
      // ANNEXE B (ClassControlLetter) : dans une classe, un chiffre ou `_` aussi.
      if (lettre || (classe && (est_chiffre(l) || l == u'_'))) {
        out = static_cast<char16_t>(l % 32);
        avancer(2);
        return true;
      }
      // ANNEXE B : `\c` sans lettre est un `\` LITTÉRAL ; le `c` (non consommé)
      // sera lu comme le caractère suivant.
      out = u'\\';
      return true;
    }
    case u'x': case u'u': {
      const size_t n = c == u'x' ? 2 : 4;
      uint32_t v = 0;
      bool hexa = true;
      for (size_t k = 1; k <= n && hexa; ++k) {
        const int h = valeur_hexa(ch(k));
        if (h < 0) hexa = false; else v = v * 16 + static_cast<uint32_t>(h);
      }
      if (hexa) { out = static_cast<char16_t>(v); avancer(n + 1); return true; }
      out = static_cast<char16_t>(c);   // ANNEXE B : `\x4` vaut « x4 »
      avancer();
      return true;
    }
    default:
      if (c < 0) return echouer(u"`\\` en fin de motif");
      // ANNEXE B (LegacyOctalEscapeSequence) : `\0`…`\377` ; `\8` et `\9` sont
      // des échappements d'identité.
      if (c >= u'0' && c <= u'7') { out = octal_herite(); return true; }
      // ANNEXE B (IdentityEscape) : TOUT caractère sauf `c` (traité plus haut).
      // ES5.1 refusait un IdentifierPart -- dont `$` : `/\$/` était une SyntaxError.
      out = static_cast<char16_t>(c);
      avancer();
      return true;
  }
}

bool AnalyseMotif::echappement(bool& simple, bool& assertion) {
  avancer();   // le `\`
  const int c = ch();
  if (c == u'b' || c == u'B') { avancer(); emettre(c == u'b' ? RxOp::WordB : RxOp::NotWordB); assertion = true; return true; }
  if (c >= u'1' && c <= u'9') {
    // DecimalEscape : une rétro-référence SI le motif a assez de groupes ; sinon
    // (ANNEXE B) un échappement octal ou d'identité, relu depuis le même chiffre.
    size_t k = 0;
    uint64_t n = 0;
    while (est_chiffre(ch(k))) {
      n = std::min<uint64_t>(n * 10 + static_cast<uint64_t>(ch(k) - u'0'), kPlafondNombre);   // SATURÉ, MONOTONE
      ++k;
    }
    if (n <= total_groupes_) {
      avancer(k);
      emettre(RxOp::Backref, static_cast<uint32_t>(n));
      return true;
    }
  }
  if (c == u'd' || c == u'D' || c == u's' || c == u'S' || c == u'w' || c == u'W') {
    avancer();
    const uint32_t k = static_cast<uint32_t>(p_.classes.size());
    RxClasse cl;
    cl.premiere = static_cast<uint32_t>(p_.plages.size());
    plages_de(static_cast<char16_t>(c), p_.plages);
    cl.n = static_cast<uint32_t>(p_.plages.size()) - cl.premiere;
    p_.classes.push_back(cl);
    emettre(RxOp::Class, k, 0);
    simple = true;
    return true;
  }
  char16_t u = 0;
  if (!echappement_caractere(u, false)) return false;
  emettre_caractere(u);
  simple = true;
  return true;
}

bool AnalyseMotif::classe() {
  avancer();   // `[`
  bool inverse = false;
  if (ch() == u'^') { inverse = true; avancer(); }
  std::vector<RxPlage> v;
  // Un ClassAtom : un caractère (ok_un = vrai) ou un ensemble (\d…).
  auto atome_de_classe = [&](char16_t& un, bool& ok_un) -> bool {
    ok_un = false;
    const int c = ch();
    if (c < 0) return echouer(u"classe `[` non fermée");
    if (c != u'\\') { un = static_cast<char16_t>(c); ok_un = true; avancer(); return true; }
    avancer();
    const int e = ch();
    // ClassEscape (§15.10.2.19) -- PAS AtomEscape : `\b` y vaut U+0008 (D.2 m20).
    if (e == u'b') { un = 0x08; ok_un = true; avancer(); return true; }
    // ANNEXE B : `\B` y vaut « B », et `\1` un échappement OCTAL (jamais une
    // rétro-référence : ES5.1 en faisait une erreur) -- par echappement_caractere.
    if (e == u'd' || e == u'D' || e == u's' || e == u'S' || e == u'w' || e == u'W') {
      avancer();
      plages_de(static_cast<char16_t>(e), v);
      return true;
    }
    if (!echappement_caractere(un, true)) return false;
    ok_un = true;
    return true;
  };
  while (ok() && ch() != u']') {
    char16_t a = 0, b = 0;
    bool un_a = false, un_b = false;
    if (!atome_de_classe(a, un_a)) return false;
    if (ch() == u'-' && ch(1) != u']' && ch(1) >= 0) {
      avancer();
      if (!atome_de_classe(b, un_b)) return false;
      // CharacterRange (§15.10.2.15) : deux caractères, dans l'ordre. ANNEXE B
      // (CharacterRangeOrUnion) : si un bout est un ENSEMBLE (`[\\d-z]`), c'est
      // l'union des deux et du `-` -- les plages de l'ensemble sont déjà dans v.
      if (!un_a || !un_b) {
        if (un_a) v.push_back({a, a});
        if (un_b) v.push_back({b, b});
        v.push_back({u'-', u'-'});
      } else {
        if (a > b) return echouer(u"plage de classe à l'envers");
        v.push_back({a, b});
      }
    } else if (un_a) {
      v.push_back({a, a});
    }
  }
  if (!ok()) return false;
  if (ch() != u']') return echouer(u"classe `[` non fermée");
  avancer();
  // UN ENSEMBLE : trié, fusionné. `[]` est VIDE (ne matche rien), `[^]` matche TOUT.
  std::sort(v.begin(), v.end(), [](const RxPlage& x, const RxPlage& y) { return x.debut < y.debut; });
  RxClasse cl;
  cl.premiere = static_cast<uint32_t>(p_.plages.size());
  for (const RxPlage& r : v) {
    if (p_.plages.size() > cl.premiere && uint32_t(p_.plages.back().fin) + 1 >= r.debut)
      p_.plages.back().fin = std::max(p_.plages.back().fin, r.fin);
    else
      p_.plages.push_back(r);
  }
  cl.n = static_cast<uint32_t>(p_.plages.size()) - cl.premiere;
  emettre(RxOp::Class, static_cast<uint32_t>(p_.classes.size()), inverse ? 1 : 0);
  p_.classes.push_back(cl);
  return true;
}

RegexCompil AnalyseMotif::programme() {
  total_groupes_ = compter_groupes(m_);
  if (!disjonction()) return interrompu_ ? RegexCompil::Interrompue : RegexCompil::Syntaxe;
  if (interrompu_) return RegexCompil::Interrompue;
  if (ch() == u')') { echouer(u"`)` sans `(`"); return RegexCompil::Syntaxe; }
  emettre(RxOp::Match);
  p_.captures = groupes_;
  return RegexCompil::Ok;
}

// S de §15.10.4.1 : `/` et fins de ligne échappés, "(?:)" pour le vide.
std::u16string source_echappee(std::u16string_view m) {
  if (m.empty()) return u"(?:)";
  std::u16string s;
  bool classe = false;
  for (size_t i = 0; i < m.size(); ++i) {
    const char16_t c = m[i];
    if (c == u'\\' && i + 1 < m.size()) {
      const char16_t d = m[i + 1];
      ++i;
      if (d == 0x0A) s += u"\\n"; else if (d == 0x0D) s += u"\\r";
      else if (d == 0x2028) s += u"\\u2028"; else if (d == 0x2029) s += u"\\u2029";
      else { s += c; s += d; }
      continue;
    }
    if (c == u'[') classe = true; else if (c == u']') classe = false;
    if (c == u'/' && !classe) s += u"\\/";
    else if (c == 0x0A) s += u"\\n"; else if (c == 0x0D) s += u"\\r";
    else if (c == 0x2028) s += u"\\u2028"; else if (c == 0x2029) s += u"\\u2029";
    else s += c;
  }
  return s;
}

}  // namespace

RegexCompil regex_compile(std::u16string_view motif, std::u16string_view drapeaux, Interrupt& in, RegexProgram& out,
                          std::u16string& erreur) {
  out = RegexProgram{};
  erreur.clear();
  // 1. LA TAILLE, AVANT TOUTE ANALYSE (§11.3).
  if (motif.size() > kMaxPatternBytes) {
    erreur = u"motif trop long (" + ascii16(std::to_string(kMaxPatternBytes)) + u" unités au plus)";
    return RegexCompil::Syntaxe;
  }
  // 2. LES DRAPEAUX (§15.10.4.1) : g, i, m, chacun une fois.
  for (char16_t f : drapeaux) {
    const uint8_t bit = f == u'g' ? kRegexGlobal : f == u'i' ? kRegexIgnoreCase : f == u'm' ? kRegexMultiline : 0;
    if (bit == 0) { erreur = u"drapeau inconnu `" + std::u16string(1, f) + u"`"; return RegexCompil::Syntaxe; }
    if (out.drapeaux & bit) { erreur = u"drapeau `" + std::u16string(1, f) + u"` répété"; return RegexCompil::Syntaxe; }
    out.drapeaux |= bit;
  }
  // ⚠️ RETIRÉ PAR LA TÂCHE R3 (la casse) : refus NOMMÉ et temporaire, sans cas.
  if (out.drapeaux & kRegexIgnoreCase) {
    erreur = u"drapeau `i` : arrive avec la tâche R3 du satellite RegExp";
    return RegexCompil::Syntaxe;
  }
  AnalyseMotif a(motif, in, out, erreur);
  const RegexCompil r = a.programme();
  if (r != RegexCompil::Ok) return r;
  out.source = source_echappee(motif);
  return RegexCompil::Ok;
}

}  // namespace sshos::web::js
