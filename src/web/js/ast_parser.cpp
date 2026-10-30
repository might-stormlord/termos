// src/web/js/ast_parser.cpp -- l'analyseur descendant d'ES5.1 + let/const +
// fonctions fléchées + gabarits, avec l'insertion automatique de `;` complète
// et les refus NOMMÉS de la syntaxe ultérieure (§5 de la spec).
//
// ⚠️ DEUX DISCIPLINES, À NE PAS CONFONDRE :
//   - la RÉCURSION est bornée par kMaxNestingDepth, via le RAII Imbrication,
//     posé aux seuls endroits où la grammaire s'imbrique vraiment
//     (instruction, affectation, préfixe unaire, `new`, corps de fonction) ;
//   - les chaînes GAUCHE-associatives sont des BOUCLES : les opérateurs
//     binaires par une pile d'opérateurs (aucune récursion du tout), la
//     virgule, le membre, l'indexation et l'appel par une boucle. Elles ne
//     touchent jamais la borne.
#include "web/js/ast_parser.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace sshos::web::js {

namespace {

// ---------------------------------------------------------------------------
// Petites aides de texte.

std::u16string ascii16(const char* s) {
  std::u16string r;
  while (*s) r += static_cast<char16_t>(static_cast<unsigned char>(*s++));
  return r;
}

void utf8_ajouter(std::string& out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

std::string utf8(const std::u16string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const char16_t c = s[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 &&
        s[i + 1] <= 0xDFFF) {
      utf8_ajouter(out, 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00));
      ++i;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      utf8_ajouter(out, 0xFFFD);   // demi-paire isolée
    } else {
      utf8_ajouter(out, c);
    }
  }
  return out;
}

// Number::toString d'ES5.1 §9.8.1 : les chiffres les plus courts qui relisent
// la même valeur, puis la mise en forme de la norme. Sert aux clés numériques
// d'un littéral objet (`{1.0: x}` a la clé "1") et au rendu de test.
std::string nombre_en_chaine(double v) {
  if (std::isnan(v)) return "NaN";
  if (v == 0) return "0";
  if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
  std::string signe;
  if (v < 0) { signe = "-"; v = -v; }
  char buf[40];
  for (int p = 1; p <= 17; ++p) {
    std::snprintf(buf, sizeof buf, "%.*e", p - 1, v);
    if (std::strtod(buf, nullptr) == v) break;
  }
  // buf : « d.ddddde±XX »
  std::string chiffres;
  const char* q = buf;
  for (; *q && *q != 'e'; ++q)
    if (*q != '.') chiffres += *q;
  const int e = std::atoi(q + 1);
  while (chiffres.size() > 1 && chiffres.back() == '0') chiffres.pop_back();
  const int k = static_cast<int>(chiffres.size());
  const int n = e + 1;
  std::string r;
  if (k <= n && n <= 21) {
    r = chiffres + std::string(static_cast<size_t>(n - k), '0');
  } else if (0 < n && n <= 21) {
    r = chiffres.substr(0, static_cast<size_t>(n)) + "." + chiffres.substr(static_cast<size_t>(n));
  } else if (-6 < n && n <= 0) {
    r = "0." + std::string(static_cast<size_t>(-n), '0') + chiffres;
  } else {
    r = chiffres.substr(0, 1);
    if (k > 1) r += "." + chiffres.substr(1);
    r += "e";
    r += (n - 1 >= 0) ? "+" : "-";
    r += std::to_string(n - 1 >= 0 ? n - 1 : 1 - n);
  }
  return signe + r;
}

const char16_t* nom_reserve(Kw k) {
  switch (k) {
    case Kw::Class: return u"class";
    case Kw::Enum: return u"enum";
    case Kw::Extends: return u"extends";
    case Kw::Super: return u"super";
    case Kw::Export: return u"export";
    case Kw::Import: return u"import";
    default: return nullptr;
  }
}

struct ContexteFonction {
  uint32_t noeud;
  bool fleche;
  uint8_t drapeaux;
};

// Les opérateurs binaires et leur précédence (ES5.1 §11.5 à §11.11). Zéro :
// pas un opérateur binaire.
struct OpBinaire {
  AstOp op = AstOp::None;
  int prec = 0;
  bool logique = false;
};

OpBinaire op_binaire(const Token& t, bool sans_in) {
  if (t.tok == Tok::Keyword) {
    if (t.kw == Kw::Instanceof) return {AstOp::InstanceOf, 7, false};
    if (t.kw == Kw::In && !sans_in) return {AstOp::In, 7, false};
    return {};
  }
  if (t.tok != Tok::Punct) return {};
  switch (t.punct) {
    case Punct::PipePipe: return {AstOp::Or, 1, true};
    case Punct::AmpAmp: return {AstOp::And, 2, true};
    case Punct::Pipe: return {AstOp::BitOr, 3, false};
    case Punct::Caret: return {AstOp::BitXor, 4, false};
    case Punct::Amp: return {AstOp::BitAnd, 5, false};
    case Punct::Eq: return {AstOp::Eq, 6, false};
    case Punct::Ne: return {AstOp::Ne, 6, false};
    case Punct::StrictEq: return {AstOp::StrictEq, 6, false};
    case Punct::StrictNe: return {AstOp::StrictNe, 6, false};
    case Punct::Lt: return {AstOp::Lt, 7, false};
    case Punct::Gt: return {AstOp::Gt, 7, false};
    case Punct::Le: return {AstOp::Le, 7, false};
    case Punct::Ge: return {AstOp::Ge, 7, false};
    case Punct::Shl: return {AstOp::Shl, 8, false};
    case Punct::Shr: return {AstOp::Shr, 8, false};
    case Punct::Ushr: return {AstOp::Ushr, 8, false};
    case Punct::Plus: return {AstOp::Add, 9, false};
    case Punct::Minus: return {AstOp::Sub, 9, false};
    case Punct::Star: return {AstOp::Mul, 10, false};
    case Punct::Slash: return {AstOp::Div, 10, false};
    case Punct::Percent: return {AstOp::Mod, 10, false};
    default: return {};
  }
}

// L'opérateur d'affectation ; None si le jeton n'en est pas un.
AstOp op_affectation(const Token& t) {
  if (t.tok != Tok::Punct) return AstOp::None;
  switch (t.punct) {
    case Punct::Assign: return AstOp::Assign;
    case Punct::PlusAssign: return AstOp::Add;
    case Punct::MinusAssign: return AstOp::Sub;
    case Punct::StarAssign: return AstOp::Mul;
    case Punct::SlashAssign: return AstOp::Div;
    case Punct::PercentAssign: return AstOp::Mod;
    case Punct::ShlAssign: return AstOp::Shl;
    case Punct::ShrAssign: return AstOp::Shr;
    case Punct::UshrAssign: return AstOp::Ushr;
    case Punct::AmpAssign: return AstOp::BitAnd;
    case Punct::PipeAssign: return AstOp::BitOr;
    case Punct::CaretAssign: return AstOp::BitXor;
    default: return AstOp::None;
  }
}

// ---------------------------------------------------------------------------
// LA DESCENTE. Une par analyse ; elle emprunte le lexeur et le compteur de
// profondeur de l'AstParser. Chaque production rend l'indice de son nœud, ou
// kNone quand `echec_` est levé -- et la PREMIÈRE erreur seule est gardée.

class Descente {
 public:
  Descente(Lexer& lx, size_t& profondeur, Ast& ast, Interrupt& in, ParseError& err, bool amorce = false)
      : lx_(lx), prof_(profondeur), ast_(ast), in_(in), err_(err), amorce_(amorce) {}

  [[nodiscard]] bool programme();
  [[nodiscard]] bool parametres_seuls(std::vector<uint32_t>& noms);
  [[nodiscard]] bool corps_seul(const std::vector<uint32_t>& noms);

 private:
  // ⚠️ LE GARDE DE LA RÉCURSION. Posé en tête de toute production qui
  // s'imbrique vraiment ; au-delà de la borne, une erreur NOMMÉE -- jamais
  // un débordement de pile.
  class Imbrication {
   public:
    explicit Imbrication(Descente& d) : d_(d) {
      if (++d_.prof_ > kMaxNestingDepth) {
        d_.echouer(u"imbrication trop profonde (" + ascii16(std::to_string(kMaxNestingDepth).c_str()) +
                   u" niveaux au plus)");
      }
    }
    ~Imbrication() { --d_.prof_; }
    Imbrication(const Imbrication&) = delete;
    Imbrication& operator=(const Imbrication&) = delete;

   private:
    Descente& d_;
  };

  Lexer& lx_;
  size_t& prof_;
  Ast& ast_;
  Interrupt& in_;
  ParseError& err_;
  // LE MODE AMORCE (§12.4) : `%nom(…)` n'est reconnu que là -- jamais dans un
  // script d'utilisateur, où `%` en position d'opérande reste une erreur ordinaire.
  const bool amorce_;
  Token cur_;
  bool echec_ = false;
  // Le jeton CONSOMMÉ juste avant cur_ était-il l'un des mots qui annoncent
  // une syntaxe ultérieure (`yield`, `async`, `await`) ? Sert à nommer le
  // refus quand l'insertion de `;` échoue juste après lui.
  const char16_t* mot_ulterieur_ = nullptr;
  std::vector<ContexteFonction> fonctions_;

  // --- Jetons ---------------------------------------------------------------
  bool avancer();
  bool verifier_jeton();
  bool relire_en_regex();
  Token jeter_un_oeil();
  [[nodiscard]] bool est(Punct p) const { return cur_.tok == Tok::Punct && cur_.punct == p; }
  [[nodiscard]] bool est(Kw k) const { return cur_.tok == Tok::Keyword && cur_.kw == k; }
  [[nodiscard]] bool est_ident(std::u16string_view nom) const {
    return cur_.tok == Tok::Ident && cur_.text == nom;
  }
  bool attendre(Punct p, const char16_t* texte);
  bool fin_d_instruction();
  void point_virgule();

  // --- Erreurs --------------------------------------------------------------
  void echouer(const std::u16string& msg, uint32_t line, uint32_t col);
  void echouer(const std::u16string& msg) { echouer(msg, cur_.line, cur_.col); }
  void refuser(std::u16string_view quoi);   // « `quoi` n'existe pas au jalon 3 »
  bool refuser_si_reserve();

  // --- Arène ----------------------------------------------------------------
  uint32_t noeud(AstKind k, uint32_t line, uint32_t col);
  uint32_t chaine(std::u16string s);
  AstNode& n(uint32_t i) { return ast_.nodes[i]; }
  [[nodiscard]] bool est_cible(uint32_t e) const;
  bool valider_cible(uint32_t e, uint32_t line, uint32_t col, bool affectation_simple);
  void marquer(uint8_t drapeau);

  // --- Instructions ---------------------------------------------------------
  uint32_t instruction();
  uint32_t bloc();
  uint32_t declarations(AstOp op, bool sans_in, bool dans_un_for, uint32_t line, uint32_t col);
  uint32_t pour();
  uint32_t aiguillage();
  uint32_t essai();
  // Le corps d'un programme, d'une fonction ou de `new Function` : prologue
  // de directives puis instructions jusqu'à `}` (ou Eof si `jusqu_a_eof`).
  bool suite_d_instructions(uint32_t parent, bool jusqu_a_eof, bool& strict);

  // --- Fonctions ------------------------------------------------------------
  uint32_t fonction(bool declaration, uint32_t line, uint32_t col);
  uint32_t fonction_apres_nom(AstKind k, uint8_t drapeaux, uint32_t nom, uint32_t line, uint32_t col);
  bool corps_de_fonction(uint32_t f, bool fleche);
  uint32_t fleche(uint32_t params, bool sans_in);

  // --- Expressions ----------------------------------------------------------
  uint32_t expression(bool sans_in);
  uint32_t affectation(bool sans_in);
  uint32_t affectation_apres(uint32_t g, uint32_t line, uint32_t col, bool sans_in);
  uint32_t conditionnelle(bool sans_in);
  uint32_t binaire(bool sans_in);
  uint32_t unaire();
  uint32_t postfixe();
  uint32_t gauche();
  uint32_t nouveau();
  bool arguments_d_appel(uint32_t appel);
  uint32_t primaire();
  uint32_t intrinseque();   // `%nom(…)`, mode amorce seulement
  uint32_t tableau();
  uint32_t objet();
  uint32_t gabarit();
};

// --- Jetons -----------------------------------------------------------------

bool Descente::verifier_jeton() {
  if (cur_.tok == Tok::Interrupted) {
    if (!echec_) {
      err_.message = u"analyse interrompue";
      err_.line = cur_.line;
      err_.col = cur_.col;
      err_.interrupted = true;
    }
    echec_ = true;
    return false;
  }
  if (cur_.tok == Tok::Error) {
    echouer(cur_.text);
    return false;
  }
  return true;
}

// ⚠️ Le jeton suivant est TOUJOURS lu avec le but Division. Une seule position
// de la grammaire lit une expression régulière -- l'opérande, dans
// primaire() -- et elle RELIT le `/` ou `/=` rencontré avec le but RegExp
// (relire_en_regex). Comme l'analyseur ne lit jamais qu'UN jeton d'avance, le
// `/` relu est le dernier lu : rien d'autre n'a été mal découpé.
bool Descente::avancer() {
  if (echec_) return false;
  mot_ulterieur_ = nullptr;
  if (cur_.tok == Tok::Ident) {
    if (cur_.text == u"yield") mot_ulterieur_ = u"yield";
    else if (cur_.text == u"async") mot_ulterieur_ = u"async";
    else if (cur_.text == u"await") mot_ulterieur_ = u"await";
  }
  cur_ = lx_.jeton_suivant(Goal::Division, in_);
  return verifier_jeton();
}

bool Descente::relire_en_regex() {
  const bool nl = cur_.newline_before;
  lx_.rembobiner(cur_.start, cur_.line, cur_.col);
  cur_ = lx_.jeton_suivant(Goal::RegExp, in_);
  cur_.newline_before = nl;
  return verifier_jeton();
}

// Le jeton d'APRÈS cur_, sans consommer cur_. Seulement après un identifiant
// (`let`, `async`), qui tient sur une ligne : le lexeur est rembobiné juste
// après lui, à la colonne calculée.
Token Descente::jeter_un_oeil() {
  const Token sauve = cur_;
  const char16_t* mot = mot_ulterieur_;
  if (!avancer()) return cur_;
  Token suivant = std::move(cur_);
  lx_.rembobiner(sauve.end, sauve.line, sauve.col + (sauve.end - sauve.start));
  cur_ = sauve;
  mot_ulterieur_ = mot;
  return suivant;
}

bool Descente::attendre(Punct p, const char16_t* texte) {
  if (echec_) return false;
  if (!est(p)) {
    if (cur_.tok == Tok::Eof) {
      echouer(u"fin de source inattendue : `" + std::u16string(texte) + u"` attendu");
    } else {
      echouer(u"`" + std::u16string(texte) + u"` attendu");
    }
    return false;
  }
  return avancer();
}

// L'INSERTION AUTOMATIQUE DE `;` (ES5.1 §7.9) : un `;` réel est consommé ;
// sinon un `;` est inséré devant `}`, devant la fin de source, et devant un
// jeton précédé d'une fin de ligne. Jamais ailleurs -- et en particulier
// JAMAIS devant un `(` ou un `[` en tête de ligne : `x\n(1)` est un appel,
// parce que gauche() a déjà consommé `(1)` avant qu'on arrive ici.
bool Descente::fin_d_instruction() {
  if (est(Punct::Semi)) return avancer();
  return est(Punct::RBrace) || cur_.tok == Tok::Eof || cur_.newline_before;
}

void Descente::point_virgule() {
  if (echec_) return;
  if (fin_d_instruction()) return;
  if (echec_) return;
  if (mot_ulterieur_ != nullptr) {
    refuser(mot_ulterieur_);
    return;
  }
  echouer(u"`;` attendu");
}

// --- Erreurs ----------------------------------------------------------------

void Descente::echouer(const std::u16string& msg, uint32_t line, uint32_t col) {
  if (echec_) return;
  echec_ = true;
  err_.message = msg;
  err_.line = line;
  err_.col = col;
  err_.interrupted = false;
}

void Descente::refuser(std::u16string_view quoi) {
  echouer(u"`" + std::u16string(quoi) + u"` n'existe pas au jalon 3");
}

bool Descente::refuser_si_reserve() {
  if (cur_.tok != Tok::Keyword) return false;
  const char16_t* nom = nom_reserve(cur_.kw);
  if (nom == nullptr) return false;
  refuser(nom);
  return true;
}

// --- Arène ------------------------------------------------------------------

uint32_t Descente::noeud(AstKind k, uint32_t line, uint32_t col) {
  AstNode nd;
  nd.kind = k;
  nd.line = line;
  nd.col = col;
  ast_.nodes.push_back(std::move(nd));
  return static_cast<uint32_t>(ast_.nodes.size() - 1);
}

uint32_t Descente::chaine(std::u16string s) {
  ast_.strings.push_back(std::move(s));
  return static_cast<uint32_t>(ast_.strings.size() - 1);
}

bool Descente::est_cible(uint32_t e) const {
  const AstKind k = ast_.nodes[e].kind;
  return k == AstKind::Ident || k == AstKind::Member || k == AstKind::Index;
}

bool Descente::valider_cible(uint32_t e, uint32_t line, uint32_t col, bool affectation_simple) {
  if (est_cible(e)) return true;
  const AstKind k = n(e).kind;
  if (affectation_simple && (k == AstKind::ArrayLit || k == AstKind::ObjectLit)) {
    echouer(u"la destructuration (`[a, b] =`, `{a, b} =`) n'existe pas au jalon 3", line, col);
  } else {
    echouer(u"cible d'affectation invalide", line, col);
  }
  return false;
}

// `arguments` ou `eval(…)` : le drapeau monte de la fonction courante jusqu'à
// la première fonction NON fléchée incluse -- une fléchée voit l'`arguments`
// de son englobante.
void Descente::marquer(uint8_t drapeau) {
  for (size_t i = fonctions_.size(); i > 0; --i) {
    fonctions_[i - 1].drapeaux |= drapeau;
    if (!fonctions_[i - 1].fleche) break;
  }
}

// --- Programme --------------------------------------------------------------

bool Descente::programme() {
  ast_ = Ast{};
  if (!avancer()) return false;
  const uint32_t prog = noeud(AstKind::Program, 1, 1);
  bool strict = false;
  if (!suite_d_instructions(prog, true, strict)) return false;
  if (strict) n(prog).flags |= kFunStrict;
  ast_.root = prog;
  return !echec_;
}

bool Descente::suite_d_instructions(uint32_t parent, bool jusqu_a_eof, bool& strict) {
  bool prologue = true;
  for (;;) {
    if (echec_) return false;
    if (cur_.tok == Tok::Eof) {
      if (jusqu_a_eof) return true;
      echouer(u"fin de source inattendue : `}` attendu");
      return false;
    }
    if (!jusqu_a_eof && est(Punct::RBrace)) return true;
    // LA DIRECTIVE (§5.3) : une instruction-expression faite d'une chaîne
    // littérale SEULE, en tête, écrite SANS échappement (12 unités, guillemets
    // compris). Reconnue, jamais appliquée.
    bool candidate = false, brute = false;
    uint32_t l = 0, c = 0;
    if (prologue) {
      if (cur_.tok == Tok::String) {
        candidate = true;
        brute = cur_.text == u"use strict" && cur_.end - cur_.start == 12;
        l = cur_.line;
        c = cur_.col;
      } else {
        prologue = false;
      }
    }
    const uint32_t s = instruction();
    if (echec_) return false;
    if (candidate) {
      const AstNode& st = n(s);
      const bool directive = st.kind == AstKind::ExprStmt &&
                             n(st.a).kind == AstKind::String && n(st.a).line == l &&
                             n(st.a).col == c;
      if (directive) {
        if (brute) strict = true;
      } else {
        prologue = false;
      }
    }
    n(parent).list.push_back(s);
  }
}

// --- Instructions -----------------------------------------------------------

uint32_t Descente::instruction() {
  Imbrication imb(*this);
  if (echec_) return kNone;
  const uint32_t l = cur_.line, c = cur_.col;

  if (cur_.tok == Tok::Punct) {
    if (est(Punct::LBrace)) return bloc();
    if (est(Punct::Semi)) {
      const uint32_t e = noeud(AstKind::Empty, l, c);
      avancer();
      return echec_ ? kNone : e;
    }
  }

  if (cur_.tok == Tok::Keyword) {
    switch (cur_.kw) {
      case Kw::Var:
      case Kw::Const: {
        const AstOp op = cur_.kw == Kw::Var ? AstOp::Var : AstOp::Const;
        if (!avancer()) return kNone;
        const uint32_t d = declarations(op, false, false, l, c);
        point_virgule();
        return echec_ ? kNone : d;
      }
      case Kw::Function:
        if (!avancer()) return kNone;
        return fonction(true, l, c);
      case Kw::If: {
        // ⚠️ `else if … else if …` est une ÉPINE DROITE (du code généré en
        // aligne des centaines) : lue par une BOUCLE, sans compter dans la
        // borne, puis reliée dans l'arène. `else { if … }` (un bloc) et les
        // branches ALORS restent des instructions imbriquées, comptées.
        std::vector<uint32_t> chaine_si;
        uint32_t il = l, ic = c;
        for (;;) {
          if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
          const uint32_t t = expression(false);
          if (!attendre(Punct::RParen, u")")) return kNone;
          const uint32_t alors = instruction();
          if (echec_) return kNone;
          const uint32_t i = noeud(AstKind::If, il, ic);
          n(i).a = t;
          n(i).b = alors;
          chaine_si.push_back(i);
          if (!est(Kw::Else)) break;
          if (!avancer()) return kNone;
          if (est(Kw::If)) {
            il = cur_.line;
            ic = cur_.col;
            continue;
          }
          const uint32_t sinon = instruction();
          if (echec_) return kNone;
          n(i).c = sinon;
          break;
        }
        for (size_t k = 0; k + 1 < chaine_si.size(); ++k) n(chaine_si[k]).c = chaine_si[k + 1];
        return chaine_si.front();
      }
      case Kw::For:
        return pour();
      case Kw::While: {
        if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
        const uint32_t t = expression(false);
        if (!attendre(Punct::RParen, u")")) return kNone;
        const uint32_t corps = instruction();
        if (echec_) return kNone;
        const uint32_t w = noeud(AstKind::While, l, c);
        n(w).a = t;
        n(w).b = corps;
        return w;
      }
      case Kw::Do: {
        if (!avancer()) return kNone;
        const uint32_t corps = instruction();
        if (echec_) return kNone;
        if (!est(Kw::While)) {
          echouer(u"`while` attendu après le corps de `do`");
          return kNone;
        }
        if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
        const uint32_t t = expression(false);
        if (!attendre(Punct::RParen, u")")) return kNone;
        // ES2015 §11.9.1 (le web réel) : un `;` est toujours inséré après le
        // `)` d'un do-while, même sur la même ligne.
        if (est(Punct::Semi) && !avancer()) return kNone;
        const uint32_t w = noeud(AstKind::DoWhile, l, c);
        n(w).a = t;
        n(w).b = corps;
        return w;
      }
      case Kw::Continue:
      case Kw::Break: {
        const AstKind k = cur_.kw == Kw::Break ? AstKind::Break : AstKind::Continue;
        if (!avancer()) return kNone;
        const uint32_t b = noeud(k, l, c);
        // PRODUCTION RESTREINTE : l'étiquette doit être sur la même ligne.
        if (cur_.tok == Tok::Ident && !cur_.newline_before) {
          n(b).str = chaine(cur_.text);
          if (!avancer()) return kNone;
        }
        point_virgule();
        return echec_ ? kNone : b;
      }
      case Kw::Return: {
        if (fonctions_.empty()) {
          echouer(u"`return` hors d'une fonction");
          return kNone;
        }
        if (!avancer()) return kNone;
        const uint32_t r = noeud(AstKind::Return, l, c);
        // PRODUCTION RESTREINTE : `return\n1` rend undefined, puis `1;`.
        if (!est(Punct::Semi) && !est(Punct::RBrace) && cur_.tok != Tok::Eof &&
            !cur_.newline_before) {
          const uint32_t e = expression(false);
          if (echec_) return kNone;
          n(r).a = e;
        }
        point_virgule();
        return echec_ ? kNone : r;
      }
      case Kw::With: {
        if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
        const uint32_t o = expression(false);
        if (!attendre(Punct::RParen, u")")) return kNone;
        const uint32_t corps = instruction();
        if (echec_) return kNone;
        const uint32_t w = noeud(AstKind::With, l, c);
        n(w).a = o;
        n(w).b = corps;
        return w;
      }
      case Kw::Switch:
        return aiguillage();
      case Kw::Throw: {
        if (!avancer()) return kNone;
        // PRODUCTION RESTREINTE, et la seule où l'insertion produirait une
        // instruction invalide (`throw;`) : une ERREUR, pas un `;`.
        if (cur_.newline_before) {
          echouer(u"fin de ligne interdite entre `throw` et son expression", l, c);
          return kNone;
        }
        const uint32_t e = expression(false);
        point_virgule();
        if (echec_) return kNone;
        const uint32_t t = noeud(AstKind::Throw, l, c);
        n(t).a = e;
        return t;
      }
      case Kw::Try:
        return essai();
      case Kw::Debugger: {
        if (!avancer()) return kNone;
        point_virgule();
        return echec_ ? kNone : noeud(AstKind::Debugger, l, c);
      }
      default:
        if (refuser_si_reserve()) return kNone;
        break;   // this, new, typeof… : une expression
    }
  }

  if (cur_.tok == Tok::Ident) {
    // `let` n'ouvre une déclaration QUE devant un identifiant : `let = 2` et
    // `let[0]` restent des expressions (ES5 : `let` est un identifiant).
    if (cur_.text == u"let") {
      const Token suivant = jeter_un_oeil();
      if (echec_) return kNone;
      if (suivant.tok == Tok::Ident) {
        if (!avancer()) return kNone;
        const uint32_t d = declarations(AstOp::Let, false, false, l, c);
        point_virgule();
        return echec_ ? kNone : d;
      }
    } else if (cur_.text == u"async") {
      const Token suivant = jeter_un_oeil();
      if (echec_) return kNone;
      if (suivant.tok == Tok::Keyword && suivant.kw == Kw::Function && !suivant.newline_before) {
        refuser(u"async function");
        return kNone;
      }
    }
  }

  // Instruction-expression, ou étiquette.
  const bool commence_par_ident = cur_.tok == Tok::Ident;
  const uint32_t e = expression(false);
  if (echec_) return kNone;
  if (commence_par_ident && n(e).kind == AstKind::Ident && est(Punct::Colon)) {
    if (!avancer()) return kNone;
    const uint32_t corps = instruction();
    if (echec_) return kNone;
    const uint32_t lab = noeud(AstKind::Labeled, l, c);
    n(lab).str = n(e).str;
    n(lab).a = corps;
    return lab;
  }
  point_virgule();
  if (echec_) return kNone;
  const uint32_t s = noeud(AstKind::ExprStmt, l, c);
  n(s).a = e;
  return s;
}

uint32_t Descente::bloc() {
  const uint32_t b = noeud(AstKind::Block, cur_.line, cur_.col);
  if (!attendre(Punct::LBrace, u"{")) return kNone;
  while (!echec_ && !est(Punct::RBrace)) {
    if (cur_.tok == Tok::Eof) {
      echouer(u"fin de source inattendue : `}` attendu");
      return kNone;
    }
    const uint32_t s = instruction();
    if (echec_) return kNone;
    n(b).list.push_back(s);
  }
  if (!attendre(Punct::RBrace, u"}")) return kNone;
  return b;
}

uint32_t Descente::declarations(AstOp op, bool sans_in, bool dans_un_for, uint32_t l, uint32_t c) {
  const uint32_t d = noeud(AstKind::VarDecl, l, c);
  n(d).op = op;
  for (;;) {
    if (est(Punct::LBrace) || est(Punct::LBracket)) {
      echouer(u"la destructuration (`var {a, b} =`, `var [a, b] =`) n'existe pas au jalon 3");
      return kNone;
    }
    if (refuser_si_reserve()) return kNone;
    if (cur_.tok != Tok::Ident) {
      echouer(u"nom de variable attendu");
      return kNone;
    }
    const uint32_t decl = noeud(AstKind::Declarator, cur_.line, cur_.col);
    n(decl).str = chaine(cur_.text);
    if (!avancer()) return kNone;
    if (est(Punct::Assign)) {
      if (!avancer()) return kNone;
      const uint32_t init = affectation(sans_in);
      if (echec_) return kNone;
      n(decl).a = init;
    } else if (op == AstOp::Const && !dans_un_for) {
      echouer(u"`const` sans initialiseur", n(decl).line, n(decl).col);
      return kNone;
    }
    n(d).list.push_back(decl);
    if (!est(Punct::Comma)) break;
    if (!avancer()) return kNone;
  }
  return d;
}

uint32_t Descente::pour() {
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
  // ⚠️ AUCUNE insertion de `;` dans cet en-tête : les deux `;` sont exigés.
  uint32_t init = kNone;
  bool decl = false;
  if (!est(Punct::Semi)) {
    AstOp op = AstOp::None;
    if (est(Kw::Var)) op = AstOp::Var;
    else if (est(Kw::Const)) op = AstOp::Const;
    else if (est_ident(u"let")) {
      const Token suivant = jeter_un_oeil();
      if (echec_) return kNone;
      if (suivant.tok == Tok::Ident) op = AstOp::Let;
    }
    if (op != AstOp::None) {
      const uint32_t dl = cur_.line, dc = cur_.col;
      if (!avancer()) return kNone;
      init = declarations(op, true, true, dl, dc);
      decl = true;
    } else {
      init = expression(true);
    }
    if (echec_) return kNone;
  }
  if (init != kNone && est(Kw::In)) {
    if (decl) {
      const AstNode& d = n(init);
      if (d.list.size() != 1 || n(d.list[0]).a != kNone) {
        echouer(u"`for (… in …)` n'admet qu'une variable, sans initialiseur", n(init).line,
                n(init).col);
        return kNone;
      }
    } else if (!valider_cible(init, n(init).line, n(init).col, true)) {
      return kNone;
    }
    if (!avancer()) return kNone;
    const uint32_t o = expression(false);
    if (!attendre(Punct::RParen, u")")) return kNone;
    const uint32_t corps = instruction();
    if (echec_) return kNone;
    const uint32_t f = noeud(AstKind::ForIn, l, c);
    n(f).a = init;
    n(f).b = o;
    n(f).c = corps;
    return f;
  }
  if (init != kNone && est_ident(u"of")) {
    refuser(u"for (… of …)");
    return kNone;
  }
  if (decl && n(init).op == AstOp::Const) {
    for (const uint32_t dcl : n(init).list) {
      if (n(dcl).a == kNone) {
        echouer(u"`const` sans initialiseur", n(dcl).line, n(dcl).col);
        return kNone;
      }
    }
  }
  if (!attendre(Punct::Semi, u";")) return kNone;
  uint32_t test = kNone, maj = kNone;
  if (!est(Punct::Semi)) {
    test = expression(false);
    if (echec_) return kNone;
  }
  if (!attendre(Punct::Semi, u";")) return kNone;
  if (!est(Punct::RParen)) {
    maj = expression(false);
    if (echec_) return kNone;
  }
  if (!attendre(Punct::RParen, u")")) return kNone;
  const uint32_t corps = instruction();
  if (echec_) return kNone;
  const uint32_t f = noeud(AstKind::For, l, c);
  n(f).a = init;
  n(f).b = test;
  n(f).c = maj;
  n(f).d = corps;
  return f;
}

uint32_t Descente::aiguillage() {
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
  const uint32_t d = expression(false);
  if (!attendre(Punct::RParen, u")") || !attendre(Punct::LBrace, u"{")) return kNone;
  const uint32_t s = noeud(AstKind::Switch, l, c);
  n(s).a = d;
  bool defaut = false;
  while (!est(Punct::RBrace)) {
    const uint32_t cl = cur_.line, cc = cur_.col;
    uint32_t test = kNone;
    if (est(Kw::Case)) {
      if (!avancer()) return kNone;
      test = expression(false);
      if (echec_) return kNone;
    } else if (est(Kw::Default)) {
      if (defaut) {
        echouer(u"deux `default` dans le même `switch`");
        return kNone;
      }
      defaut = true;
      if (!avancer()) return kNone;
    } else {
      echouer(u"`case` ou `default` attendu");
      return kNone;
    }
    if (!attendre(Punct::Colon, u":")) return kNone;
    const uint32_t cas = noeud(AstKind::Case, cl, cc);
    n(cas).a = test;
    while (!est(Punct::RBrace) && !est(Kw::Case) && !est(Kw::Default)) {
      if (cur_.tok == Tok::Eof) {
        echouer(u"fin de source inattendue : `}` attendu");
        return kNone;
      }
      const uint32_t st = instruction();
      if (echec_) return kNone;
      n(cas).list.push_back(st);
    }
    n(s).list.push_back(cas);
  }
  if (!attendre(Punct::RBrace, u"}")) return kNone;
  return s;
}

uint32_t Descente::essai() {
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer()) return kNone;
  const uint32_t bl = bloc();
  if (echec_) return kNone;
  const uint32_t t = noeud(AstKind::Try, l, c);
  n(t).a = bl;
  bool rattrape = false;
  if (est(Kw::Catch)) {
    rattrape = true;
    if (!avancer() || !attendre(Punct::LParen, u"(")) return kNone;
    if (est(Punct::LBrace) || est(Punct::LBracket)) {
      echouer(u"la destructuration (`catch ({a, b})`) n'existe pas au jalon 3");
      return kNone;
    }
    if (cur_.tok != Tok::Ident) {
      echouer(u"nom du paramètre de `catch` attendu");
      return kNone;
    }
    n(t).str = chaine(cur_.text);
    if (!avancer() || !attendre(Punct::RParen, u")")) return kNone;
    const uint32_t cb = bloc();
    if (echec_) return kNone;
    n(t).b = cb;
  }
  if (est(Kw::Finally)) {
    if (!avancer()) return kNone;
    const uint32_t fb = bloc();
    if (echec_) return kNone;
    n(t).c = fb;
  } else if (!rattrape) {
    echouer(u"`catch` ou `finally` attendu");
    return kNone;
  }
  return t;
}

// --- Fonctions --------------------------------------------------------------

// Après le mot-clé `function`.
uint32_t Descente::fonction(bool declaration, uint32_t l, uint32_t c) {
  if (est(Punct::Star)) {
    refuser(u"function*");
    return kNone;
  }
  uint32_t nom = kNone;
  if (refuser_si_reserve()) return kNone;
  if (cur_.tok == Tok::Ident) {
    nom = chaine(cur_.text);
    if (!avancer()) return kNone;
  } else if (declaration) {
    echouer(u"nom de fonction attendu");
    return kNone;
  }
  return fonction_apres_nom(declaration ? AstKind::FunctionDecl : AstKind::Function,
                            declaration ? 0 : kFunExpression, nom, l, c);
}

// `(paramètres) { corps }`.
uint32_t Descente::fonction_apres_nom(AstKind k, uint8_t drapeaux, uint32_t nom, uint32_t l,
                                      uint32_t c) {
  const uint32_t f = noeud(k, l, c);
  n(f).flags = drapeaux;
  n(f).str = nom;
  if (!attendre(Punct::LParen, u"(")) return kNone;
  while (!est(Punct::RParen)) {
    if (est(Punct::Ellipsis)) {
      refuser(u"...");
      return kNone;
    }
    if (est(Punct::LBrace) || est(Punct::LBracket)) {
      echouer(u"la destructuration (`function ({a, b})`) n'existe pas au jalon 3");
      return kNone;
    }
    if (refuser_si_reserve()) return kNone;
    if (cur_.tok != Tok::Ident) {
      echouer(u"nom de paramètre attendu");
      return kNone;
    }
    const uint32_t p = chaine(cur_.text);
    n(f).list.push_back(p);
    if (!avancer()) return kNone;
    if (est(Punct::Assign)) {
      echouer(u"les paramètres par défaut (`a = 1`) n'existent pas au jalon 3");
      return kNone;
    }
    if (!est(Punct::Comma)) break;
    if (!avancer()) return kNone;
  }
  if (!attendre(Punct::RParen, u")")) return kNone;
  if (!corps_de_fonction(f, false)) return kNone;
  return f;
}

bool Descente::corps_de_fonction(uint32_t f, bool est_fleche) {
  Imbrication imb(*this);
  if (echec_) return false;
  const uint32_t b = noeud(AstKind::Block, cur_.line, cur_.col);
  if (!attendre(Punct::LBrace, u"{")) return false;
  fonctions_.push_back({f, est_fleche, 0});
  bool strict = false;
  const bool ok = suite_d_instructions(b, false, strict);
  const uint8_t dr = fonctions_.back().drapeaux;
  fonctions_.pop_back();
  if (!ok || !attendre(Punct::RBrace, u"}")) return false;
  n(f).a = b;
  n(f).flags |= dr;
  if (strict) n(f).flags |= kFunStrict;
  return true;
}

// `params` a été lu comme une EXPRESSION (`x`, `(a, b)`, `()`) ; cur_ est
// `=>`. On la RÉINTERPRÈTE en liste de paramètres.
uint32_t Descente::fleche(uint32_t params, bool sans_in) {
  if (cur_.newline_before) {
    echouer(u"fin de ligne interdite devant `=>`");
    return kNone;
  }
  const uint32_t f = noeud(AstKind::Function, n(params).line, n(params).col);
  n(f).flags = kFunArrow;
  if (n(params).kind == AstKind::Ident) {
    n(f).list.push_back(n(params).str);
  } else if (n(params).kind == AstKind::Sequence) {
    for (size_t i = 0; i < n(params).list.size(); ++i) {
      const uint32_t p = n(params).list[i];
      if (n(p).kind != AstKind::Ident) {
        echouer(u"paramètre de fonction fléchée invalide (un identifiant seul est permis)",
                n(p).line, n(p).col);
        return kNone;
      }
      const uint32_t s = n(p).str;
      n(f).list.push_back(s);
    }
  } else {
    echouer(u"paramètres de fonction fléchée invalides (un identifiant seul est permis)",
            n(params).line, n(params).col);
    return kNone;
  }
  if (!avancer()) return kNone;
  if (est(Punct::LBrace)) {
    if (!corps_de_fonction(f, true)) return kNone;
    return f;
  }
  // Corps CONCIS : une expression d'affectation.
  fonctions_.push_back({f, true, 0});
  const uint32_t e = affectation(sans_in);
  const uint8_t dr = fonctions_.back().drapeaux;
  fonctions_.pop_back();
  if (echec_) return kNone;
  n(f).a = e;
  n(f).flags |= static_cast<uint8_t>(dr | kFunConciseBody);
  return f;
}

// --- Expressions ------------------------------------------------------------

// La VIRGULE : une boucle.
uint32_t Descente::expression(bool sans_in) {
  const uint32_t premier = affectation(sans_in);
  if (echec_) return kNone;
  if (!est(Punct::Comma)) return premier;
  const uint32_t s = noeud(AstKind::Sequence, n(premier).line, n(premier).col);
  n(s).list.push_back(premier);
  while (est(Punct::Comma)) {
    if (!avancer()) return kNone;
    const uint32_t e = affectation(sans_in);
    if (echec_) return kNone;
    n(s).list.push_back(e);
  }
  return s;
}

// L'AFFECTATION, associative À DROITE : `a=b=c` récurse, donc compte.
uint32_t Descente::affectation(bool sans_in) {
  Imbrication imb(*this);
  if (echec_) return kNone;
  const uint32_t l = cur_.line, c = cur_.col;
  const uint32_t g = conditionnelle(sans_in);
  if (echec_) return kNone;
  return affectation_apres(g, l, c, sans_in);
}

// La suite d'une affectation dont la partie gauche (`g`, une
// conditionnelle déjà lue, commencée en line:col) est connue : `=>`, un
// opérateur d'affectation, ou rien.
uint32_t Descente::affectation_apres(uint32_t g, uint32_t l, uint32_t c, bool sans_in) {
  if (est(Punct::Arrow)) return fleche(g, sans_in);
  const AstOp op = op_affectation(cur_);
  if (op == AstOp::None) return g;
  if (!valider_cible(g, l, c, op == AstOp::Assign)) return kNone;
  if (!avancer()) return kNone;
  const uint32_t d = affectation(sans_in);
  if (echec_) return kNone;
  const uint32_t a = noeud(AstKind::Assign, l, c);
  n(a).op = op;
  n(a).a = g;
  n(a).b = d;
  return a;
}

// LA CONDITIONNELLE. ⚠️ Sa branche SINON est une ÉPINE DROITE, et terser y
// compile toute une table de correspondance (`1===x?a:2===x?b:…`, des
// centaines de maillons) : elle est lue par une BOUCLE, sans compter dans la
// borne, puis l'épine est reliée dans l'arène. La branche ALORS, elle,
// imbrique vraiment (`a?a?…:c:c`) : affectation(), donc comptée.
uint32_t Descente::conditionnelle(bool sans_in) {
  const uint32_t t = binaire(sans_in);
  if (echec_ || !est(Punct::Question)) return t;
  std::vector<uint32_t> chaine_q;
  uint32_t test = t;
  uint32_t queue = kNone;
  for (;;) {
    if (!avancer()) return kNone;   // `?`
    const uint32_t alors = affectation(false);
    if (!attendre(Punct::Colon, u":")) return kNone;
    const uint32_t q = noeud(AstKind::Conditional, n(test).line, n(test).col);
    n(q).a = test;
    n(q).b = alors;
    chaine_q.push_back(q);
    // La branche SINON : une AssignmentExpression. Si elle commence par une
    // conditionnelle, on boucle ; sinon on la termine comme une affectation.
    const uint32_t l = cur_.line, c = cur_.col;
    const uint32_t g = binaire(sans_in);
    if (echec_) return kNone;
    if (est(Punct::Question)) {
      test = g;
      continue;
    }
    queue = affectation_apres(g, l, c, sans_in);
    if (echec_) return kNone;
    break;
  }
  for (size_t k = 0; k + 1 < chaine_q.size(); ++k) n(chaine_q[k]).c = chaine_q[k + 1];
  n(chaine_q.back()).c = queue;
  return chaine_q.front();
}

// LES DIX NIVEAUX BINAIRES, sans AUCUNE récursion : une pile d'opérateurs
// (tous gauche-associatifs). `a+a+…` cent mille fois : une boucle, une
// profondeur de récursion nulle, une épine gauche de cent mille nœuds.
uint32_t Descente::binaire(bool sans_in) {
  const uint32_t premier = unaire();
  if (echec_) return kNone;
  OpBinaire o = op_binaire(cur_, sans_in);
  if (o.prec == 0) return premier;   // le cas courant : aucune allocation

  std::vector<uint32_t> valeurs{premier};
  std::vector<OpBinaire> ops;
  auto reduire = [&]() {
    const OpBinaire top = ops.back();
    ops.pop_back();
    const uint32_t b = valeurs.back();
    valeurs.pop_back();
    const uint32_t a = valeurs.back();
    const uint32_t r = noeud(top.logique ? AstKind::Logical : AstKind::Binary, n(a).line, n(a).col);
    n(r).op = top.op;
    n(r).a = a;
    n(r).b = b;
    valeurs.back() = r;
  };
  while (o.prec != 0) {
    while (!ops.empty() && ops.back().prec >= o.prec) reduire();
    ops.push_back(o);
    if (!avancer()) return kNone;
    const uint32_t v = unaire();
    if (echec_) return kNone;
    valeurs.push_back(v);
    o = op_binaire(cur_, sans_in);
  }
  while (!ops.empty()) reduire();
  return valeurs.back();
}

// PRÉFIXE UNAIRE : `!!!!…` récurse, donc compte.
uint32_t Descente::unaire() {
  AstOp op = AstOp::None;
  bool maj = false;
  if (cur_.tok == Tok::Punct) {
    switch (cur_.punct) {
      case Punct::Bang: op = AstOp::Not; break;
      case Punct::Tilde: op = AstOp::BitNot; break;
      case Punct::Plus: op = AstOp::Plus; break;
      case Punct::Minus: op = AstOp::Neg; break;
      case Punct::PlusPlus: op = AstOp::PreInc; maj = true; break;
      case Punct::MinusMinus: op = AstOp::PreDec; maj = true; break;
      default: break;
    }
  } else if (cur_.tok == Tok::Keyword) {
    switch (cur_.kw) {
      case Kw::Delete: op = AstOp::Delete; break;
      case Kw::Void: op = AstOp::Void; break;
      case Kw::Typeof: op = AstOp::Typeof; break;
      default: break;
    }
  }
  if (op == AstOp::None) return postfixe();
  Imbrication imb(*this);
  if (echec_) return kNone;
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer()) return kNone;
  const uint32_t arg = unaire();
  if (echec_) return kNone;
  if (maj && !valider_cible(arg, n(arg).line, n(arg).col, false)) return kNone;
  const uint32_t u = noeud(maj ? AstKind::Update : AstKind::Unary, l, c);
  n(u).op = op;
  n(u).a = arg;
  return u;
}

// `++`/`--` POSTFIXES : production restreinte, `a\n++b` vaut `a; ++b`.
uint32_t Descente::postfixe() {
  const uint32_t e = gauche();
  if (echec_) return kNone;
  if ((est(Punct::PlusPlus) || est(Punct::MinusMinus)) && !cur_.newline_before) {
    const AstOp op = est(Punct::PlusPlus) ? AstOp::PostInc : AstOp::PostDec;
    if (!valider_cible(e, cur_.line, cur_.col, false)) return kNone;
    if (!avancer()) return kNone;
    const uint32_t u = noeud(AstKind::Update, n(e).line, n(e).col);
    n(u).op = op;
    n(u).a = e;
    return u;
  }
  return e;
}

// MEMBRE, INDEXATION, APPEL : une BOUCLE. `a.b.b.b…` ne récurse pas.
uint32_t Descente::gauche() {
  uint32_t e = est(Kw::New) ? nouveau() : primaire();
  if (echec_) return kNone;
  for (;;) {
    if (est(Punct::Dot)) {
      if (!avancer()) return kNone;
      if (cur_.tok != Tok::Ident && cur_.tok != Tok::Keyword) {
        echouer(u"nom de propriété attendu après `.`");
        return kNone;
      }
      const uint32_t m = noeud(AstKind::Member, n(e).line, n(e).col);
      n(m).a = e;
      n(m).str = chaine(cur_.text);
      if (!avancer()) return kNone;
      e = m;
    } else if (est(Punct::LBracket)) {
      if (!avancer()) return kNone;
      const uint32_t k = expression(false);
      if (!attendre(Punct::RBracket, u"]")) return kNone;
      const uint32_t x = noeud(AstKind::Index, n(e).line, n(e).col);
      n(x).a = e;
      n(x).b = k;
      e = x;
    } else if (est(Punct::LParen)) {
      // ⚠️ Pas d'insertion de `;` devant `(` : `x\n(1)` est un APPEL.
      const uint32_t appel = noeud(AstKind::Call, n(e).line, n(e).col);
      n(appel).a = e;
      if (n(e).kind == AstKind::Ident && ast_.strings[n(e).str] == u"eval") {
        marquer(kFunHasDirectEval);
      }
      if (!arguments_d_appel(appel)) return kNone;
      e = appel;
    } else if (cur_.tok == Tok::NoSubstTemplate || cur_.tok == Tok::TemplateHead) {
      echouer(u"les gabarits étiquetés (`f`…``) n'existent pas au jalon 3");
      return kNone;
    } else {
      return e;
    }
  }
}

// `new` : MemberExpression puis arguments optionnels. `new new F()()`
// récurse, donc compte.
uint32_t Descente::nouveau() {
  Imbrication imb(*this);
  if (echec_) return kNone;
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer()) return kNone;
  uint32_t e = est(Kw::New) ? nouveau() : primaire();
  if (echec_) return kNone;
  for (;;) {
    if (est(Punct::Dot)) {
      if (!avancer()) return kNone;
      if (cur_.tok != Tok::Ident && cur_.tok != Tok::Keyword) {
        echouer(u"nom de propriété attendu après `.`");
        return kNone;
      }
      const uint32_t m = noeud(AstKind::Member, n(e).line, n(e).col);
      n(m).a = e;
      n(m).str = chaine(cur_.text);
      if (!avancer()) return kNone;
      e = m;
    } else if (est(Punct::LBracket)) {
      if (!avancer()) return kNone;
      const uint32_t k = expression(false);
      if (!attendre(Punct::RBracket, u"]")) return kNone;
      const uint32_t x = noeud(AstKind::Index, n(e).line, n(e).col);
      n(x).a = e;
      n(x).b = k;
      e = x;
    } else if (cur_.tok == Tok::NoSubstTemplate || cur_.tok == Tok::TemplateHead) {
      echouer(u"les gabarits étiquetés (`f`…``) n'existent pas au jalon 3");
      return kNone;
    } else {
      break;
    }
  }
  const uint32_t nw = noeud(AstKind::New, l, c);
  n(nw).a = e;
  if (est(Punct::LParen) && !arguments_d_appel(nw)) return kNone;
  return nw;
}

bool Descente::arguments_d_appel(uint32_t appel) {
  if (!avancer()) return false;   // `(`
  while (!est(Punct::RParen)) {
    const uint32_t a = affectation(false);
    if (echec_) return false;
    n(appel).list.push_back(a);
    if (!est(Punct::Comma)) break;
    if (!avancer()) return false;
    if (est(Punct::RParen)) {
      echouer(u"argument attendu après `,`");
      return false;
    }
  }
  return attendre(Punct::RParen, u")");
}

uint32_t Descente::primaire() {
  const uint32_t l = cur_.line, c = cur_.col;
  switch (cur_.tok) {
    case Tok::Ident: {
      const uint32_t i = noeud(AstKind::Ident, l, c);
      if (cur_.text == u"arguments") marquer(kFunUsesArguments);
      n(i).str = chaine(cur_.text);
      return avancer() ? i : kNone;
    }
    case Tok::Number: {
      const uint32_t i = noeud(AstKind::Number, l, c);
      n(i).num = cur_.number;
      return avancer() ? i : kNone;
    }
    case Tok::String: {
      const uint32_t i = noeud(AstKind::String, l, c);
      n(i).str = chaine(cur_.text);
      return avancer() ? i : kNone;
    }
    case Tok::NoSubstTemplate:
    case Tok::TemplateHead:
      return gabarit();
    case Tok::Keyword:
      switch (cur_.kw) {
        case Kw::This: {
          const uint32_t i = noeud(AstKind::This, l, c);
          return avancer() ? i : kNone;
        }
        case Kw::Null: {
          const uint32_t i = noeud(AstKind::Null, l, c);
          return avancer() ? i : kNone;
        }
        case Kw::True: {
          const uint32_t i = noeud(AstKind::True, l, c);
          return avancer() ? i : kNone;
        }
        case Kw::False: {
          const uint32_t i = noeud(AstKind::False, l, c);
          return avancer() ? i : kNone;
        }
        case Kw::Function:
          if (!avancer()) return kNone;
          return fonction(false, l, c);
        default:
          if (refuser_si_reserve()) return kNone;
          echouer(u"mot-clé `" + cur_.text + u"` inattendu");
          return kNone;
      }
    case Tok::Punct:
      switch (cur_.punct) {
        case Punct::Slash:
        case Punct::SlashAssign: {
          // Position d'OPÉRANDE : le `/` ouvre une expression régulière.
          if (!relire_en_regex()) return kNone;
          const uint32_t i = noeud(AstKind::Regex, l, c);
          n(i).str = chaine(cur_.text);
          n(i).a = chaine(cur_.flags);
          return avancer() ? i : kNone;
        }
        case Punct::LParen: {
          if (!avancer()) return kNone;
          if (est(Punct::RParen)) {
            // `()` n'est une expression que devant `=>` : une Sequence VIDE,
            // que affectation() réinterprète aussitôt.
            if (!avancer()) return kNone;
            if (!est(Punct::Arrow)) {
              echouer(u"expression attendue entre `(` et `)`", l, c);
              return kNone;
            }
            return noeud(AstKind::Sequence, l, c);
          }
          const uint32_t e = expression(false);
          if (!attendre(Punct::RParen, u")")) return kNone;
          return e;
        }
        case Punct::LBracket:
          return tableau();
        case Punct::LBrace:
          return objet();
        case Punct::Ellipsis:
          refuser(u"...");
          return kNone;
        case Punct::Percent:
          if (amorce_) return intrinseque();
          echouer(u"expression attendue");
          return kNone;
        default:
          echouer(u"expression attendue");
          return kNone;
      }
    case Tok::Eof:
      echouer(u"fin de source inattendue : expression attendue");
      return kNone;
    default:
      echouer(u"expression attendue");
      return kNone;
  }
}

// `%nom(a…)` (§12.4) : `%`, un identifiant, puis des arguments lus comme ceux
// d'un appel (affectation() : kMaxNestingDepth compris). Le compilateur, en
// mode Bootstrap, résout le nom ; ici, seule la forme est vérifiée.
uint32_t Descente::intrinseque() {
  const uint32_t l = cur_.line, c = cur_.col;
  if (!avancer()) return kNone;   // `%`
  if (cur_.tok != Tok::Ident) {
    echouer(u"nom d'intrinsèque attendu après `%`");
    return kNone;
  }
  const uint32_t i = noeud(AstKind::Intrinsic, l, c);
  n(i).str = chaine(cur_.text);
  if (!avancer()) return kNone;
  if (!est(Punct::LParen)) {
    echouer(u"`(` attendu après une intrinsèque");
    return kNone;
  }
  if (!arguments_d_appel(i)) return kNone;
  return i;
}

uint32_t Descente::tableau() {
  const uint32_t t = noeud(AstKind::ArrayLit, cur_.line, cur_.col);
  if (!avancer()) return kNone;   // `[`
  while (!est(Punct::RBracket)) {
    if (est(Punct::Comma)) {
      n(t).list.push_back(kNone);   // un trou
      if (!avancer()) return kNone;
      continue;
    }
    const uint32_t e = affectation(false);
    if (echec_) return kNone;
    n(t).list.push_back(e);
    if (!est(Punct::Comma)) break;
    if (!avancer()) return kNone;
  }
  if (!attendre(Punct::RBracket, u"]")) return kNone;
  return t;
}

uint32_t Descente::objet() {
  const uint32_t o = noeud(AstKind::ObjectLit, cur_.line, cur_.col);
  if (!avancer()) return kNone;   // `{`
  while (!est(Punct::RBrace)) {
    const uint32_t pl = cur_.line, pc = cur_.col;
    if (est(Punct::LBracket)) {
      echouer(u"les clés calculées (`[k]:`) n'existent pas au jalon 3");
      return kNone;
    }
    if (est(Punct::Ellipsis)) {
      refuser(u"...");
      return kNone;
    }
    std::u16string cle;
    const bool accesseur_possible =
        cur_.tok == Tok::Ident && (cur_.text == u"get" || cur_.text == u"set");
    const bool est_get = accesseur_possible && cur_.text == u"get";
    auto lire_cle = [&]() -> bool {
      if (cur_.tok == Tok::Ident || cur_.tok == Tok::Keyword || cur_.tok == Tok::String) {
        cle = cur_.text;
      } else if (cur_.tok == Tok::Number) {
        cle = ascii16(nombre_en_chaine(cur_.number).c_str());
      } else {
        echouer(u"nom de propriété attendu");
        return false;
      }
      return avancer();
    };
    if (!lire_cle()) return kNone;
    const uint32_t p = noeud(AstKind::Prop, pl, pc);
    if (accesseur_possible && !est(Punct::Colon) && !est(Punct::LParen) &&
        !est(Punct::Comma) && !est(Punct::RBrace)) {
      // `get nom() {…}` / `set nom(v) {…}`.
      if (!lire_cle()) return kNone;
      n(p).str = chaine(cle);
      n(p).op = est_get ? AstOp::Getter : AstOp::Setter;
      const uint32_t f = fonction_apres_nom(AstKind::Function, kFunExpression, kNone, pl, pc);
      if (echec_) return kNone;
      const size_t nb = n(f).list.size();
      if (est_get && nb != 0) {
        echouer(u"un accesseur `get` ne prend aucun paramètre", pl, pc);
        return kNone;
      }
      if (!est_get && nb != 1) {
        echouer(u"un accesseur `set` prend exactement un paramètre", pl, pc);
        return kNone;
      }
      n(p).a = f;
    } else if (est(Punct::Colon)) {
      if (!avancer()) return kNone;
      const uint32_t v = affectation(false);
      if (echec_) return kNone;
      n(p).str = chaine(cle);
      n(p).op = AstOp::Init;
      n(p).a = v;
    } else if (est(Punct::LParen)) {
      echouer(u"les méthodes abrégées (`{ f() {} }`) n'existent pas au jalon 3", pl, pc);
      return kNone;
    } else {
      echouer(u"les propriétés abrégées (`{a, b}`) n'existent pas au jalon 3", pl, pc);
      return kNone;
    }
    n(o).list.push_back(p);
    if (!est(Punct::Comma)) break;
    if (!avancer()) return kNone;
  }
  if (!attendre(Punct::RBrace, u"}")) return kNone;
  return o;
}

// GABARIT : morceaux cuits et substitutions alternés. Le `}` qui ferme une
// substitution est relu par le lexeur comme suite du gabarit -- l'analyseur
// seul sait qu'il ne ferme pas un bloc.
uint32_t Descente::gabarit() {
  const uint32_t t = noeud(AstKind::Template, cur_.line, cur_.col);
  auto morceau = [&]() {
    const uint32_t s = noeud(AstKind::String, cur_.line, cur_.col);
    n(s).str = chaine(cur_.text);
    n(t).list.push_back(s);
  };
  morceau();
  if (cur_.tok == Tok::NoSubstTemplate) return avancer() ? t : kNone;
  for (;;) {
    if (!avancer()) return kNone;   // après `${`
    const uint32_t e = expression(false);
    if (echec_) return kNone;
    n(t).list.push_back(e);
    if (!est(Punct::RBrace)) {
      echouer(u"`}` attendu pour fermer la substitution du gabarit");
      return kNone;
    }
    cur_ = lx_.suite_de_gabarit(in_);
    if (!verifier_jeton()) return kNone;
    morceau();
    if (cur_.tok == Tok::TemplateTail) return avancer() ? t : kNone;
  }
}

// --- new Function -----------------------------------------------------------

bool Descente::parametres_seuls(std::vector<uint32_t>& noms) {
  if (!avancer()) return false;
  while (cur_.tok != Tok::Eof) {
    if (est(Punct::Ellipsis)) {
      refuser(u"...");
      return false;
    }
    if (refuser_si_reserve()) return false;
    if (cur_.tok != Tok::Ident) {
      echouer(u"nom de paramètre attendu");
      return false;
    }
    noms.push_back(chaine(cur_.text));
    if (!avancer()) return false;
    if (cur_.tok == Tok::Eof) break;
    if (!attendre(Punct::Comma, u",")) return false;
    if (cur_.tok == Tok::Eof) {
      echouer(u"nom de paramètre attendu après `,`");
      return false;
    }
  }
  return true;
}

bool Descente::corps_seul(const std::vector<uint32_t>& noms) {
  Imbrication imb(*this);
  if (echec_) return false;
  if (!avancer()) return false;
  const uint32_t f = noeud(AstKind::Function, 1, 1);
  n(f).flags = kFunExpression;
  n(f).list = noms;
  const uint32_t b = noeud(AstKind::Block, 1, 1);
  fonctions_.push_back({f, false, 0});
  bool strict = false;
  const bool ok = suite_d_instructions(b, true, strict);
  const uint8_t dr = fonctions_.back().drapeaux;
  fonctions_.pop_back();
  if (!ok) return false;
  n(f).a = b;
  n(f).flags |= dr;
  if (strict) n(f).flags |= kFunStrict;
  ast_.root = f;
  return true;
}

// ---------------------------------------------------------------------------
// LE RENDU DE TEST, ITÉRATIF : une pile de morceaux (texte, ou nœud à
// développer). L'épine gauche de cent mille nœuds s'imprime sans récursion.

struct Morceau {
  bool texte;
  uint32_t noeud;
  std::string s;
};

std::string op_texte(AstOp op) {
  switch (op) {
    case AstOp::Add: return "+";
    case AstOp::Sub: return "-";
    case AstOp::Mul: return "*";
    case AstOp::Div: return "/";
    case AstOp::Mod: return "%";
    case AstOp::Shl: return "<<";
    case AstOp::Shr: return ">>";
    case AstOp::Ushr: return ">>>";
    case AstOp::BitAnd: return "&";
    case AstOp::BitOr: return "|";
    case AstOp::BitXor: return "^";
    case AstOp::Eq: return "==";
    case AstOp::Ne: return "!=";
    case AstOp::StrictEq: return "===";
    case AstOp::StrictNe: return "!==";
    case AstOp::Lt: return "<";
    case AstOp::Gt: return ">";
    case AstOp::Le: return "<=";
    case AstOp::Ge: return ">=";
    case AstOp::In: return "in";
    case AstOp::InstanceOf: return "instanceof";
    case AstOp::And: return "&&";
    case AstOp::Or: return "||";
    case AstOp::Neg: return "-";
    case AstOp::Plus: return "+";
    case AstOp::Not: return "!";
    case AstOp::BitNot: return "~";
    case AstOp::Typeof: return "typeof";
    case AstOp::Void: return "void";
    case AstOp::Delete: return "delete";
    case AstOp::PreInc: return "++pre";
    case AstOp::PreDec: return "--pre";
    case AstOp::PostInc: return "++post";
    case AstOp::PostDec: return "--post";
    case AstOp::Assign: return "=";
    case AstOp::Var: return "var";
    case AstOp::Let: return "let";
    case AstOp::Const: return "const";
    case AstOp::Init: return "init";
    case AstOp::Getter: return "get";
    case AstOp::Setter: return "set";
    case AstOp::None: return "?";
  }
  return "?";
}

class Rendu {
 public:
  explicit Rendu(const Ast& ast) : ast_(ast) {}

  std::string rendre() {
    if (ast_.root == kNone) return "";
    pile_.push_back({false, ast_.root, {}});
    while (!pile_.empty()) {
      Morceau m = std::move(pile_.back());
      pile_.pop_back();
      if (m.texte) out_ += m.s;
      else developper(m.noeud);
    }
    return out_;
  }

 private:
  const Ast& ast_;
  std::string out_;
  std::vector<Morceau> pile_;
  std::vector<Morceau> tmp_;

  std::string chaine(uint32_t i) const { return i == kNone ? "_" : utf8(ast_.strings[i]); }
  static std::string citee(const std::string& s) {
    std::string r = "\"";
    for (const char ch : s) {
      if (ch == '"' || ch == '\\') { r += '\\'; r += ch; }
      else if (ch == '\n') r += "\\n";
      else r += ch;
    }
    return r + "\"";
  }
  void t(std::string s) { tmp_.push_back({true, kNone, std::move(s)}); }
  void x(uint32_t i) {
    if (i == kNone) t("_");
    else tmp_.push_back({false, i, {}});
  }
  // « (tete a b c) » ; les fils séparés par une espace.
  void forme(std::string tete, std::initializer_list<uint32_t> fils) {
    t("(" + std::move(tete));
    for (const uint32_t f : fils) { t(" "); x(f); }
    t(")");
  }
  // Instructions séparées par « ; ».
  void suite(const std::vector<uint32_t>& l) {
    for (size_t i = 0; i < l.size(); ++i) {
      if (i) t("; ");
      x(l[i]);
    }
  }
  void params(const AstNode& nd) {
    std::string s = "(";
    for (size_t i = 0; i < nd.list.size(); ++i) {
      if (i) s += " ";
      s += chaine(nd.list[i]);
    }
    t(s + ")");
  }

  void developper(uint32_t i) {
    const AstNode& nd = ast_.nodes[i];
    tmp_.clear();
    switch (nd.kind) {
      case AstKind::Number: t(nombre_en_chaine(nd.num)); break;
      case AstKind::String: t(citee(chaine(nd.str))); break;
      case AstKind::Template:
        t("(template");
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Regex: t("/" + chaine(nd.str) + "/" + chaine(nd.a)); break;
      case AstKind::Ident: t(chaine(nd.str)); break;
      case AstKind::This: t("this"); break;
      case AstKind::Null: t("null"); break;
      case AstKind::True: t("true"); break;
      case AstKind::False: t("false"); break;
      case AstKind::ArrayLit:
        t("(array");
        for (const uint32_t f : nd.list) {
          t(" ");
          if (f == kNone) t("hole");
          else x(f);
        }
        t(")");
        break;
      case AstKind::ObjectLit:
        t("(object");
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Prop:
        if (nd.op == AstOp::Init) {
          t("(" + chaine(nd.str) + " ");
        } else {
          t("(" + op_texte(nd.op) + " " + chaine(nd.str) + " ");
        }
        x(nd.a);
        t(")");
        break;
      case AstKind::Function:
      case AstKind::FunctionDecl:
        if (nd.flags & kFunArrow) {
          t("(=> ");
        } else {
          t(nd.str == kNone ? "(function " : "(function " + chaine(nd.str) + " ");
        }
        params(nd);
        t(" ");
        x(nd.a);
        t(")");
        break;
      case AstKind::Member:
        t("(. ");
        x(nd.a);
        t(" " + chaine(nd.str) + ")");
        break;
      case AstKind::Index: forme("index", {nd.a, nd.b}); break;
      case AstKind::Intrinsic:
        t("(%" + chaine(nd.str));
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Call:
      case AstKind::New:
        t(nd.kind == AstKind::Call ? "(call " : "(new ");
        x(nd.a);
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Unary:
      case AstKind::Update: forme(op_texte(nd.op), {nd.a}); break;
      case AstKind::Binary:
      case AstKind::Logical: forme(op_texte(nd.op), {nd.a, nd.b}); break;
      case AstKind::Conditional: forme("?", {nd.a, nd.b, nd.c}); break;
      case AstKind::Assign:
        forme(nd.op == AstOp::Assign ? "=" : op_texte(nd.op) + "=", {nd.a, nd.b});
        break;
      case AstKind::Sequence:
        t("(,");
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Program: suite(nd.list); break;
      case AstKind::VarDecl:
        t("(" + op_texte(nd.op));
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Declarator:
        if (nd.a == kNone) {
          t("(" + chaine(nd.str) + ")");
        } else {
          t("(" + chaine(nd.str) + " ");
          x(nd.a);
          t(")");
        }
        break;
      case AstKind::ExprStmt: x(nd.a); break;
      case AstKind::Block:
        t(nd.list.empty() ? "(block" : "(block ");
        suite(nd.list);
        t(")");
        break;
      case AstKind::Empty: t("(empty)"); break;
      case AstKind::Debugger: t("(debugger)"); break;
      case AstKind::If:
        if (nd.c == kNone) forme("if", {nd.a, nd.b});
        else forme("if", {nd.a, nd.b, nd.c});
        break;
      case AstKind::For: forme("for", {nd.a, nd.b, nd.c, nd.d}); break;
      case AstKind::ForIn: forme("for-in", {nd.a, nd.b, nd.c}); break;
      case AstKind::While: forme("while", {nd.a, nd.b}); break;
      case AstKind::DoWhile: forme("do-while", {nd.a, nd.b}); break;
      case AstKind::Continue:
      case AstKind::Break: {
        std::string s = nd.kind == AstKind::Break ? "(break" : "(continue";
        if (nd.str != kNone) s += " " + chaine(nd.str);
        t(s + ")");
        break;
      }
      case AstKind::Return:
        if (nd.a == kNone) t("(return)");
        else forme("return", {nd.a});
        break;
      case AstKind::With: forme("with", {nd.a, nd.b}); break;
      case AstKind::Switch:
        t("(switch ");
        x(nd.a);
        for (const uint32_t f : nd.list) { t(" "); x(f); }
        t(")");
        break;
      case AstKind::Case:
        if (nd.a == kNone) {
          t("(default");
        } else {
          t("(case ");
          x(nd.a);
        }
        if (!nd.list.empty()) t(" ");
        suite(nd.list);
        t(")");
        break;
      case AstKind::Labeled:
        t("(label " + chaine(nd.str) + " ");
        x(nd.a);
        t(")");
        break;
      case AstKind::Throw: forme("throw", {nd.a}); break;
      case AstKind::Try:
        t("(try ");
        x(nd.a);
        t(" " + chaine(nd.str) + " ");
        x(nd.b);
        t(" ");
        x(nd.c);
        t(")");
        break;
    }
    // Empilés à l'envers : le premier morceau sort le premier.
    for (size_t k = tmp_.size(); k > 0; --k) pile_.push_back(std::move(tmp_[k - 1]));
  }
};

}  // namespace

AstParser::AstParser(std::u16string_view source, bool amorce) : lx_(source), amorce_(amorce) {}

bool AstParser::parse_program(Ast& out, Interrupt& in, ParseError& err) {
  err = ParseError{};
  Descente d(lx_, profondeur_, out, in, err, amorce_);
  return d.programme();
}

bool AstParser::parse_function_parts(std::u16string_view params, Ast& out, Interrupt& in,
                                     ParseError& err) {
  err = ParseError{};
  out = Ast{};
  std::vector<uint32_t> noms;
  {
    Lexer lp(params);
    size_t prof = 0;
    Descente dp(lp, prof, out, in, err);
    if (!dp.parametres_seuls(noms)) return false;
  }
  Descente d(lx_, profondeur_, out, in, err);
  return d.corps_seul(noms);
}

std::string ast_to_sexpr_for_tests(const Ast& ast) { return Rendu(ast).rendre(); }

}  // namespace sshos::web::js
