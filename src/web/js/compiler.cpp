// src/web/js/compiler.cpp -- l'arbre jetable vers le bytecode.
//
// LA FORME DE LA DESCENTE. `expr()` et `instr()` récursent sur l'IMBRICATION
// RÉELLE -- celle que l'analyseur compte et borne à kMaxNestingDepth. Tout ce
// qu'il lit par une boucle SANS le compter est descendu ici par une boucle :
//   - l'épine GAUCHE binaire/logique (une seule famille : la pile d'opérateurs
//     de l'analyseur les mêle) ;
//   - l'épine GAUCHE membre/indexation/appel (une seule famille : gauche()
//     les mêle) ;
//   - l'épine DROITE du sinon de `?:` et celle des `else if`.
// Les corps de fonctions ne récursent pas non plus : une FILE, compilée après
// le programme, dans l'ordre de rencontre.
#include "web/js/compiler.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "web/js/ast.hpp"
#include "web/js/ast_parser.hpp"
#include "web/js/native.hpp"
#include "web/js/opcode.hpp"
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {

namespace {

// UNE ENTRÉE DE LA PILE DES CONTRÔLES : ce qu'un saut sortant (break,
// continue, return) TRAVERSE, et ce qu'il doit défaire en le traversant.
struct Controle {
  enum class Genre : uint8_t {
    Boucle,       // cible de break et de continue
    Aiguillage,   // switch : cible de break
    Etiquette,    // instruction étiquetée qui n'est pas une boucle : cible de break étiqueté
    Portee,       // un maillon poussé (bloc let/const, with, catch) : PopScope en traversant
    Essai,        // région d'un `catch` : TryEnd en traversant
    Finale,       // région d'un `finally` : TryEnd PUIS une copie du bloc en traversant
    Tenue,        // des valeurs sur la pile d'opérandes (l'exception d'un finally relancé)
  };
  Genre genre;
  uint32_t tenues = 0;                         // valeurs retirées (Pop) en traversant
  uint32_t finale = kNone;                     // Finale : le bloc à recopier
  // Finale : les portées COMPILÉES ouvertes à l'ouverture du `try` (tailles de
  // lexicales_ et de catch_ouverts_). Une copie du bloc, émise par un saut qui sort
  // d'un bloc let ou d'un catch, ne doit pas voir leurs noms : à l'exécution, leur
  // portée est déjà dépilée (PopScope de traverser_un, cas Portee).
  size_t lexicales_ouvertes = 0, catch_ouverts = 0;
  std::vector<std::u16string_view> etiquettes;
  std::vector<uint32_t> sorties;               // opérandes des sauts `break` à recoudre
  std::vector<uint32_t> suites;                // opérandes des sauts `continue` à recoudre
};

// Recherche HÉTÉROGÈNE (C++20) : un nom cherché par sa vue, sans fabriquer
// une std::u16string par opcode émis.
struct HachageVue {
  using is_transparent = void;
  size_t operator()(std::u16string_view s) const { return std::hash<std::u16string_view>{}(s); }
};
using TableDeTextes = std::unordered_map<std::u16string, uint32_t, HachageVue, std::equal_to<>>;

struct EnAttente {
  uint32_t gabarit;
  uint32_t noeud;
};

class Compilation {
 public:
  Compilation(Heap& h, const Ast& ast, CompileMode mode, Interrupt& in, CompileError& err)
      : h_(h), ast_(ast), mode_(mode), in_(in), err_(err) {}
  ~Compilation() { rendre(); }
  Compilation(const Compilation&) = delete;
  Compilation& operator=(const Compilation&) = delete;

  [[nodiscard]] Chunk* compiler();

 private:
  void programme();   // le gabarit [0] d'un Program ou d'un Eval

 private:
  // --- outillage ------------------------------------------------------------
  const AstNode& N(uint32_t i) const { return ast_.nodes[i]; }
  std::u16string_view S(uint32_t i) const { return ast_.strings[i]; }
  void echouer(std::u16string msg, uint32_t line, uint32_t col);
  void epuise() { echouer_tas(u"mémoire du moteur épuisée pendant la compilation"); }
  // Un échec PAR LE TAS : err.heap posé, seulement si c'est le PREMIER échec.
  void echouer_tas(std::u16string msg) {
    if (echec_) return;
    echouer(std::move(msg), ligne_, col_);
    err_.heap = true;
  }
  void situer(const AstNode& n) {
    ligne_ = n.line;
    col_ = n.col;
  }

  uint32_t ici() const { return static_cast<uint32_t>(code_.size()); }
  template <class T>
  bool reserver(std::vector<T>& v, size_t n, size_t& compte);
  void rendre() {
    h_.decharge(compte_code_ + compte_lignes_ + compte_noms_ + compte_motifs_);
    compte_code_ = compte_lignes_ = compte_noms_ = compte_motifs_ = 0;
  }
  uint32_t emettre(Op op);                     // rend le pc de l'instruction
  void emettre_u8(Op op, uint32_t x);
  void emettre_u32(Op op, uint32_t x);
  uint32_t saut(Op op);                        // rend la position de l'opérande à recoudre
  void recoudre(uint32_t pos, uint32_t cible);
  void ecrire_u32(uint32_t pos, uint32_t x);

  uint32_t cst_nombre(double d);
  uint32_t cst_chaine(std::u16string_view s);  // CONTENU : new_string, jamais interné
  uint32_t cst_nom(std::u16string_view s);     // NOM : interné (§7.1)
  Str* nom(std::u16string_view s);

  // --- fonctions ------------------------------------------------------------
  // LE GABARIT d'un nœud de fonction : créé (et son corps mis en file) la
  // PREMIÈRE fois, rendu tel quel ensuite -- une copie de `finally` recompile
  // le bloc, pas les fonctions qu'il contient. `neuf` dit si c'est la première.
  uint32_t nouveau_gabarit(uint32_t fnoeud, bool* neuf = nullptr);
  void corps_de_fonction(const EnAttente& f);
  void ajouter_var(uint32_t chaine);
  bool declarer_lexicales(const std::vector<uint32_t>& instrs, bool tester_seulement);
  std::vector<std::u16string_view> noms_lexicaux(const std::vector<uint32_t>& instrs) const;
  bool nom_lexical_ouvert(std::u16string_view nom) const;

  // --- expressions ----------------------------------------------------------
  void expr(uint32_t id);
  void binaire(uint32_t id);
  void chaine_gauche(uint32_t id);
  void conditionnelle(uint32_t id);
  void unaire(uint32_t id);
  void mise_a_jour(uint32_t id);
  void affectation(uint32_t id);
  void arguments(const AstNode& appel, Op op);
  void intrinseque(uint32_t id);               // `%nom(…)`, mode Bootstrap seulement

  // --- instructions ---------------------------------------------------------
  void instr(uint32_t id);
  void suite(const std::vector<uint32_t>& instrs);
  void bloc(const std::vector<uint32_t>& instrs);
  void declaration(uint32_t id);
  void si(uint32_t id);
  void etiquetee(uint32_t id);
  void boucle(uint32_t id, std::vector<std::u16string_view> etiquettes);
  void aiguillage(uint32_t id, std::vector<std::u16string_view> etiquettes);
  void essai(uint32_t id);
  void corps_d_essai(uint32_t a, uint32_t param, uint32_t b);
  void rupture(uint32_t id);
  void retour(uint32_t id);
  void traverser(size_t jusqu_a);              // défait les contrôles au-dessus de `jusqu_a`
  void traverser_un(size_t i, uint32_t tenues_sous = 0);
  void ouvrir(Controle::Genre g, uint32_t tenues = 0) {
    Controle c;
    c.genre = g;
    c.tenues = tenues;
    controles_.push_back(std::move(c));
  }
  void fermer_cible(uint32_t sortie, uint32_t suite_cible);

  Heap& h_;
  const Ast& ast_;
  CompileMode mode_;
  Interrupt& in_;
  CompileError& err_;
  bool echec_ = false;
  uint32_t ligne_ = 1, col_ = 1;

  std::vector<uint8_t> code_;
  std::vector<Value> constantes_;
  std::vector<FunctionTemplate> gabarits_;
  std::vector<std::pair<uint32_t, uint32_t>> lignes_;
  // LA TABLE LATÉRALE DU REFUS NOMMÉ (chunk.hpp) : (pc d'un Call dont l'appelé
  // est `o.nom`, indice de `nom`). Croissante par construction : le code n'est
  // jamais qu'ALLONGÉ (corps de fonctions et copies de finally compris).
  std::vector<std::pair<uint32_t, uint32_t>> noms_appeles_;
  // CE QUE code_, lignes_ ET noms_appeles_ IMPUTENT AU TAS PENDANT LA
  // COMPILATION, à leur capacité. Rendu au scellement (new_chunk recharge le
  // montant final) ou par le destructeur sur un échec : la symétrie est celle du ~Heap.
  size_t compte_code_ = 0, compte_lignes_ = 0, compte_noms_ = 0;
  // LES PROGRAMMES DES LITTÉRAUX `/…/` (Chunk::motifs), dans l'ordre de leurs
  // `NewRegex k` ; compte_motifs_ : Σ octets(), CHARGÉ à chaque littéral et rendu
  // par rendre() exactement comme compte_code_ (new_chunk recharge au scellement).
  std::vector<std::unique_ptr<RegexProgram>> motifs_;
  size_t compte_motifs_ = 0;
  std::unordered_map<uint64_t, uint32_t> nombres_;
  TableDeTextes chaines_;
  TableDeTextes noms_;
  std::vector<EnAttente> file_;

  // État de la fonction en cours.
  uint32_t g_ = 0;                             // son gabarit
  bool programme_ = true;                      // une instruction-expression fixe la complétion
  std::vector<Controle> controles_;
  std::unordered_set<Str*> vars_vues_;
  // LES NOMS LEXICAUX (let/const) des portées OUVERTES de la fonction en
  // cours, du corps (ou du programme) au bloc courant : une fonction de bloc
  // homonyme de l'un d'eux n'est PAS remontée (annexe B.3.3).
  std::vector<std::vector<std::u16string_view>> lexicales_;
  // Les déclarations de fonction LIÉES À LEUR BLOC (instanciées à l'entrée du
  // bloc) : instr() ne les remonte pas.
  std::unordered_set<uint32_t> lies_au_bloc_;
  // nœud de fonction -> son gabarit (nouveau_gabarit).
  std::unordered_map<uint32_t, uint32_t> gabarit_du_noeud_;

  // --- LA RÉSOLUTION STATIQUE DE L'AMORCE (mode Bootstrap seul, ronde 1 de 12a) ---
  // L'amorce ne lit AUCUN nom global (Global Constraints) : un script peut écraser
  // tout global. Chaque nom lu ou écrit (GetName, GetNameCall, TypeofName, SetName,
  // DeleteName) y doit se résoudre dans une portée englobante DE L'AMORCE --
  // jamais dans le programme de tête, dont les noms sont des globaux. La
  // résolution est statique : ni `with` ni eval direct n'y sont admis. Les
  // références sont relevées pendant l'émission, et jugées à la fin (les `var`
  // remontent : une fonction n'en connaît toutes qu'une fois son corps fini).
  struct RefAmorce {
    uint32_t gabarit;
    std::vector<std::u16string_view> visibles;   // let/const et catch OUVERTS au point de référence
    std::u16string_view nom;
    uint32_t ligne, col;
  };
  std::vector<RefAmorce> refs_amorce_;
  std::vector<uint32_t> parent_amorce_;                         // gabarit -> gabarit englobant
  std::vector<std::vector<std::u16string_view>> visibles_amorce_;   // gabarit -> let/catch ouverts à sa définition
  std::vector<std::u16string_view> catch_ouverts_;             // les paramètres de catch ouverts (fonction en cours)
  std::vector<std::u16string_view> visibles_ici() const;
  bool declare_dans(uint32_t g, std::u16string_view nom) const;
  void noter_ref_amorce(Op op, uint32_t cst);
  void juger_refs_amorce();
};

// Fait de la place pour `n` éléments de plus en CHARGEANT le tas AVANT
// d'allouer (croissance géométrique) : le bytecode est borné par le plafond du
// tas PENDANT la compilation. ⚠️ Sans cela, les copies de `finally` imbriqués
// (deux par niveau : 2^profondeur) grossissaient hors de tout plafond.
template <class T>
bool Compilation::reserver(std::vector<T>& v, size_t n, size_t& compte) {
  if (v.size() + n <= v.capacity()) return true;
  const size_t voulu = std::max({v.capacity() * 2, v.size() + n, size_t(64)});
  if (!h_.charge(voulu * sizeof(T) - compte)) return false;
  v.reserve(voulu);
  const size_t tenu = v.capacity() * sizeof(T);
  if (tenu > voulu * sizeof(T)) h_.charge_forced(tenu - voulu * sizeof(T));   // jamais sous-compté
  compte = tenu;
  return true;
}

void Compilation::echouer(std::u16string msg, uint32_t line, uint32_t col) {
  if (echec_) return;
  echec_ = true;
  err_.message = std::move(msg);
  err_.line = line;
  err_.col = col;
  err_.interrupted = false;
  err_.heap = false;
}

// LE POLL DU COMPILATEUR : un par instruction émise (§15.1).
uint32_t Compilation::emettre(Op op) {
  in_.poll();
  if (in_.stopped()) {
    if (!echec_) {
      echouer(u"compilation interrompue", ligne_, col_);
      err_.interrupted = true;
    }
  }
  const uint32_t pc = ici();
  if (echec_) return pc;
  if (!reserver(code_, op_length(op), compte_code_) || !reserver(lignes_, 1, compte_lignes_)) {
    echouer_tas(u"script trop volumineux : son bytecode dépasse le plafond mémoire du moteur");
    return pc;
  }
  if (lignes_.empty() || lignes_.back().second != ligne_) {
    if (!lignes_.empty() && lignes_.back().first == pc) lignes_.back().second = ligne_;
    else lignes_.emplace_back(pc, ligne_);
  }
  code_.resize(code_.size() + op_length(op), 0);
  code_[pc] = static_cast<uint8_t>(op);
  return pc;
}

void Compilation::ecrire_u32(uint32_t pos, uint32_t x) {
  if (echec_ || pos + 4 > code_.size()) return;
  code_[pos] = static_cast<uint8_t>(x);
  code_[pos + 1] = static_cast<uint8_t>(x >> 8);
  code_[pos + 2] = static_cast<uint8_t>(x >> 16);
  code_[pos + 3] = static_cast<uint8_t>(x >> 24);
}

void Compilation::emettre_u8(Op op, uint32_t x) {
  const uint32_t pc = emettre(op);
  if (!echec_) code_[pc + 1] = static_cast<uint8_t>(x);
}

void Compilation::emettre_u32(Op op, uint32_t x) {
  const uint32_t pc = emettre(op);
  ecrire_u32(pc + 1, x);
  if (mode_ == CompileMode::Bootstrap && !echec_) noter_ref_amorce(op, x);
}

std::vector<std::u16string_view> Compilation::visibles_ici() const {
  std::vector<std::u16string_view> v(catch_ouverts_);
  for (const auto& niveau : lexicales_) v.insert(v.end(), niveau.begin(), niveau.end());
  return v;
}

// Un nom lu ou écrit par l'amorce : relevé avec ce qui est ouvert ICI. Le
// programme de tête (gabarit 0) ne déclare rien : ses noms sont des globaux.
void Compilation::noter_ref_amorce(Op op, uint32_t cst) {
  switch (op) {
    case Op::GetName: case Op::GetNameCall: case Op::TypeofName: case Op::SetName: case Op::DeleteName:
      break;
    default:
      return;
  }
  if (cst >= constantes_.size() || !constantes_[cst].is_string()) return;
  refs_amorce_.push_back({g_, g_ == 0 ? std::vector<std::u16string_view>{} : visibles_ici(),
                          constantes_[cst].as_str()->view(), ligne_, col_});
}

// Ce que le gabarit `g` déclare pour son corps : paramètres, `var`, fonctions
// remontées, son propre nom (expression de fonction non fléchée, comme
// Vm::creer_fonction le lie), `arguments` (non fléchée).
bool Compilation::declare_dans(uint32_t g, std::u16string_view nom) const {
  const FunctionTemplate& t = gabarits_[g];
  for (const Str* p : t.parametres)
    if (p != nullptr && p->view() == nom) return true;
  for (const Str* v : t.vars)
    if (v->view() == nom) return true;
  for (uint32_t f : t.fonctions)
    if (gabarits_[f].nom != nullptr && gabarits_[f].nom->view() == nom) return true;
  const bool fleche = (t.flags & kFunArrow) != 0;
  if (!fleche && (t.flags & kFunExpression) && t.nom != nullptr && t.nom->view() == nom) return true;
  return !fleche && nom == u"arguments";
}

// LE JUGEMENT, une fois tous les corps compilés. Un nom libre est une erreur de
// compilation NOMMÉE : un défaut de construction de l'amorce (bootstrap.hpp).
void Compilation::juger_refs_amorce() {
  auto contient = [](const std::vector<std::u16string_view>& v, std::u16string_view n) {
    return std::find(v.begin(), v.end(), n) != v.end();
  };
  for (const RefAmorce& r : refs_amorce_) {
    bool resolu = contient(r.visibles, r.nom);   // vide au programme de tête (noter_ref_amorce)
    for (uint32_t g = r.gabarit; !resolu && g != 0 && g < parent_amorce_.size(); g = parent_amorce_[g]) {
      if (declare_dans(g, r.nom)) resolu = true;
      else if (contient(visibles_amorce_[g], r.nom)) resolu = true;   // vide sous le programme de tête
    }
    if (!resolu) {
      echouer(u"l'amorce lit le nom libre `" + std::u16string(r.nom) +
                  u"` : un global, qu'un script peut écraser (défaut de construction)",
              r.ligne, r.col);
      return;
    }
  }
}

uint32_t Compilation::saut(Op op) { return emettre(op) + 1; }

void Compilation::recoudre(uint32_t pos, uint32_t cible) { ecrire_u32(pos, cible); }

uint32_t Compilation::cst_nombre(double d) {
  uint64_t bits;
  std::memcpy(&bits, &d, sizeof bits);
  auto it = nombres_.find(bits);
  if (it != nombres_.end()) return it->second;
  const uint32_t i = static_cast<uint32_t>(constantes_.size());
  constantes_.push_back(Value::number(d));
  nombres_.emplace(bits, i);
  return i;
}

uint32_t Compilation::cst_chaine(std::u16string_view s) {
  auto it = chaines_.find(s);
  if (it != chaines_.end()) return it->second;
  Str* x = h_.new_string(s);
  if (x == nullptr) {
    epuise();
    return 0;
  }
  const uint32_t i = static_cast<uint32_t>(constantes_.size());
  constantes_.push_back(Value::string(x));
  chaines_.emplace(std::u16string(s), i);
  return i;
}

Str* Compilation::nom(std::u16string_view s) {
  Str* x = h_.intern(s);
  if (x == nullptr) epuise();
  return x;
}

uint32_t Compilation::cst_nom(std::u16string_view s) {
  auto it = noms_.find(s);
  if (it != noms_.end()) return it->second;
  Str* x = nom(s);
  if (x == nullptr) return 0;
  const uint32_t i = static_cast<uint32_t>(constantes_.size());
  constantes_.push_back(Value::string(x));
  noms_.emplace(std::u16string(s), i);
  return i;
}

// --- fonctions ----------------------------------------------------------------

uint32_t Compilation::nouveau_gabarit(uint32_t fnoeud, bool* neuf) {
  // Un même nœud n'appartient qu'à UNE fonction englobante : toutes ses
  // copies (celles d'un `finally`) désignent le même gabarit.
  if (const auto it = gabarit_du_noeud_.find(fnoeud); it != gabarit_du_noeud_.end()) {
    if (neuf != nullptr) *neuf = false;
    return it->second;
  }
  if (neuf != nullptr) *neuf = true;
  const AstNode& f = N(fnoeud);
  FunctionTemplate g;
  if (f.str != kNone) g.nom = nom(S(f.str));
  for (uint32_t p : f.list) g.parametres.push_back(nom(S(p)));
  g.flags = f.flags;
  // UNE INTÉGRÉE (§12.3) : `this` brut, ni `prototype` ni [[Construct]].
  if (mode_ == CompileMode::Bootstrap) g.flags |= kFunBuiltin;
  g.ligne = f.line;
  const uint32_t i = static_cast<uint32_t>(gabarits_.size());
  gabarits_.push_back(std::move(g));
  if (mode_ == CompileMode::Bootstrap) {
    // Sa portée englobante : le gabarit en cours, et ce qui y est ouvert ICI.
    parent_amorce_.resize(i + 1, 0);
    visibles_amorce_.resize(i + 1);
    parent_amorce_[i] = g_;
    visibles_amorce_[i] = g_ == 0 ? std::vector<std::u16string_view>{} : visibles_ici();
  }
  file_.push_back({i, fnoeud});
  gabarit_du_noeud_.emplace(fnoeud, i);
  return i;
}

void Compilation::ajouter_var(uint32_t chaine) {
  Str* s = nom(S(chaine));
  if (s == nullptr) return;
  if (vars_vues_.insert(s).second) gabarits_[g_].vars.push_back(s);   // INTERNÉS : le pointeur suffit
}

// Les `let`/`const` DIRECTEMENT dans cette suite d'instructions : un
// DeclLexical chacun (zone morte jusqu'à son InitLexical). Rend vrai s'il y en a.
bool Compilation::declarer_lexicales(const std::vector<uint32_t>& instrs, bool tester_seulement) {
  bool trouve = false;
  for (uint32_t s : instrs) {
    const AstNode& d = N(s);
    if (d.kind != AstKind::VarDecl || d.op == AstOp::Var) continue;
    trouve = true;
    if (tester_seulement) return true;
    for (uint32_t dc : d.list) {
      situer(N(dc));
      const uint32_t pc = emettre(Op::DeclLexical);
      ecrire_u32(pc + 1, cst_nom(S(N(dc).str)));
      if (!echec_) code_[pc + 5] = d.op == AstOp::Const ? 1 : 0;
    }
  }
  return trouve;
}

std::vector<std::u16string_view> Compilation::noms_lexicaux(const std::vector<uint32_t>& instrs) const {
  std::vector<std::u16string_view> noms;
  for (uint32_t s : instrs) {
    const AstNode& d = N(s);
    if (d.kind != AstKind::VarDecl || d.op == AstOp::Var) continue;
    for (uint32_t dc : d.list) noms.push_back(S(N(dc).str));
  }
  return noms;
}

bool Compilation::nom_lexical_ouvert(std::u16string_view nom) const {
  for (const auto& niveau : lexicales_)
    for (std::u16string_view x : niveau)
      if (x == nom) return true;
  return false;
}

void Compilation::corps_de_fonction(const EnAttente& f) {
  const AstNode& fn = N(f.noeud);
  g_ = f.gabarit;
  programme_ = false;
  catch_ouverts_.clear();
  controles_.clear();
  vars_vues_.clear();
  lexicales_.clear();
  gabarits_[g_].entree = ici();
  situer(fn);
  if (fn.flags & kFunConciseBody) {
    expr(fn.a);
    emettre(Op::Return);
    return;
  }
  const AstNode& corps = N(fn.a);
  lexicales_.push_back(noms_lexicaux(corps.list));
  // `let arguments` au niveau du corps : pas d'objet `arguments` (ES2015
  // §9.2.12 étape 18) -- sinon DeclLexical trouverait la liaison déjà posée.
  for (std::u16string_view x : lexicales_.back())
    if (x == u"arguments") gabarits_[g_].flags |= kFunLexicalArguments;
  declarer_lexicales(corps.list, false);
  suite(corps.list);
  emettre(Op::Undef);
  emettre(Op::Return);
}

// --- expressions --------------------------------------------------------------

Op op_binaire(AstOp op) {
  switch (op) {
    case AstOp::Add: return Op::Add;
    case AstOp::Sub: return Op::Sub;
    case AstOp::Mul: return Op::Mul;
    case AstOp::Div: return Op::Div;
    case AstOp::Mod: return Op::Mod;
    case AstOp::Shl: return Op::Shl;
    case AstOp::Shr: return Op::Shr;
    case AstOp::Ushr: return Op::Ushr;
    case AstOp::BitAnd: return Op::BitAnd;
    case AstOp::BitOr: return Op::BitOr;
    case AstOp::BitXor: return Op::BitXor;
    case AstOp::Eq: return Op::Eq;
    case AstOp::Ne: return Op::Ne;
    case AstOp::StrictEq: return Op::StrictEq;
    case AstOp::StrictNe: return Op::StrictNe;
    case AstOp::Lt: return Op::Lt;
    case AstOp::Gt: return Op::Gt;
    case AstOp::Le: return Op::Le;
    case AstOp::Ge: return Op::Ge;
    case AstOp::In: return Op::In;
    case AstOp::InstanceOf: return Op::InstanceOf;
    default: return Op::kCount;   // pas un opérateur binaire : l'appelant échoue
  }
}

void Compilation::expr(uint32_t id) {
  if (echec_) return;
  const AstNode& n = N(id);
  situer(n);
  switch (n.kind) {
    case AstKind::Number: emettre_u32(Op::Const, cst_nombre(n.num)); return;
    case AstKind::String: emettre_u32(Op::Const, cst_chaine(S(n.str))); return;
    case AstKind::Template: {
      // ⚠️ ToStringOp, PAS l'Add seul : Add ferait ToPrimitive PAR DÉFAUT, et
      // un objet dont valueOf diffère de toString (une Date) donnerait un
      // résultat différent de la norme.
      expr(n.list[0]);
      for (size_t k = 1; k + 1 < n.list.size(); k += 2) {
        expr(n.list[k]);
        situer(n);
        emettre(Op::ToStringOp);
        emettre(Op::Add);
        expr(n.list[k + 1]);
        emettre(Op::Add);
      }
      return;
    }
    case AstKind::Regex: {
      // ES5.1 §7.8.5 : compilé ICI, une fois par script ; une erreur de motif est
      // une erreur PRÉCOCE (§16) -- le script entier ne s'exécute pas.
      auto prog = std::make_unique<RegexProgram>();
      std::u16string erreur;
      switch (regex_compile(S(n.str), S(n.a), in_, *prog, erreur)) {
        case RegexCompil::Ok: break;
        case RegexCompil::Interrompue:
          if (!echec_) {
            echouer(u"compilation interrompue", n.line, n.col);
            err_.interrupted = true;
          }
          return;
        case RegexCompil::Syntaxe:
          echouer(u"expression régulière invalide : " + erreur, n.line, n.col);
          return;
      }
      // CHARGÉ pendant la compilation, comme code_ (Compilation::reserver) : rendu
      // par rendre(), rechargé au scellement par new_chunk.
      if (!h_.charge(prog->octets())) {
        echouer_tas(u"script trop volumineux : ses expressions régulières dépassent le plafond mémoire du moteur");
        return;
      }
      compte_motifs_ += prog->octets();
      motifs_.push_back(std::move(prog));
      emettre_u32(Op::NewRegex, static_cast<uint32_t>(motifs_.size() - 1));
      return;
    }
    case AstKind::Ident: emettre_u32(Op::GetName, cst_nom(S(n.str))); return;
    case AstKind::This: emettre(Op::This); return;
    case AstKind::Null: emettre(Op::Null); return;
    case AstKind::True: emettre(Op::True); return;
    case AstKind::False: emettre(Op::False); return;
    case AstKind::ArrayLit: {
      emettre(Op::NewArray);
      for (size_t i = 0; i < n.list.size(); ++i) {
        if (n.list[i] == kNone) continue;   // un trou : sauté
        expr(n.list[i]);
        emettre_u32(Op::InitElem, static_cast<uint32_t>(i));
      }
      // Trous de QUEUE : `[1,,]` a pour longueur 2, que nul InitElem ne donne.
      if (!n.list.empty() && n.list.back() == kNone) {
        situer(n);
        emettre_u32(Op::SetArrayLength, static_cast<uint32_t>(n.list.size()));
      }
      return;
    }
    case AstKind::ObjectLit:
      emettre(Op::NewObject);
      for (uint32_t pid : n.list) {
        const AstNode& p = N(pid);
        expr(p.a);
        situer(p);
        const Op op = p.op == AstOp::Getter ? Op::InitGetter
                      : p.op == AstOp::Setter ? Op::InitSetter
                                              : Op::InitProp;
        emettre_u32(op, cst_nom(S(p.str)));
      }
      return;
    case AstKind::Function: emettre_u32(Op::Closure, nouveau_gabarit(id)); return;
    case AstKind::Member:
    case AstKind::Index:
    case AstKind::Call: chaine_gauche(id); return;
    case AstKind::New:
      expr(n.a);
      for (uint32_t a : n.list) expr(a);
      situer(n);
      arguments(n, Op::New);
      return;
    case AstKind::Unary: unaire(id); return;
    case AstKind::Update: mise_a_jour(id); return;
    case AstKind::Binary:
    case AstKind::Logical: binaire(id); return;
    case AstKind::Conditional: conditionnelle(id); return;
    case AstKind::Assign: affectation(id); return;
    case AstKind::Sequence:
      if (n.list.empty()) {
        emettre(Op::Undef);
        return;
      }
      for (size_t i = 0; i < n.list.size(); ++i) {
        if (i > 0) emettre(Op::Pop);
        expr(n.list[i]);
      }
      return;
    case AstKind::Intrinsic: intrinseque(id); return;
    default:
      echouer(u"nœud d'expression inattendu (défaut interne du compilateur)", n.line, n.col);
      return;
  }
}

// L'opérande u8 d'un appel : au-delà de 255 arguments, un refus NOMMÉ.
void Compilation::arguments(const AstNode& appel, Op op) {
  if (appel.list.size() > 255) {
    echouer(u"un appel à plus de 255 arguments n'est pas pris en charge", appel.line, appel.col);
    return;
  }
  emettre_u8(op, static_cast<uint32_t>(appel.list.size()));
}

// `%nom(a…)` (§12.4). `%Call(f, t, a…)` est un appel ORDINAIRE (f, t, a…, Call n) :
// un natif ne peut pas appeler de JS, et l'amorce ne peut pas compter sur
// Function.prototype.call, qu'un script peut écraser. Sinon : la ligne de
// kNatives de porteur Intrinseque et de même nom (recherche linéaire), dont
// l'arité doit être exactement le nombre d'arguments ; puis les arguments et
// `CallIntrinsic id argc`. Un nom inconnu ou une arité fausse : une erreur de
// compilation NOMMÉE -- un défaut de construction de l'amorce (bootstrap.hpp).
void Compilation::intrinseque(uint32_t id) {
  const AstNode& n = N(id);
  const std::u16string_view nom = S(n.str);
  // L'analyseur ne produit ce nœud qu'en mode amorce (AstParser, `amorce`) : c'est
  // LUI le garde d'un script d'utilisateur (cas web_js_a_user_script_cannot_call_an_intrinsic).
  assert(mode_ == CompileMode::Bootstrap && "`%nom` hors de l'amorce");
  if (nom == u"Call") {
    if (n.list.size() < 2) {
      echouer(u"%Call exige une fonction et un receveur", n.line, n.col);
      return;
    }
    for (uint32_t a : n.list) expr(a);
    situer(n);
    if (n.list.size() - 2 > 255) {
      echouer(u"un appel à plus de 255 arguments n'est pas pris en charge", n.line, n.col);
      return;
    }
    emettre_u8(Op::Call, static_cast<uint32_t>(n.list.size() - 2));
    return;
  }
  const NativeEntry* ligne = nullptr;
  for (const NativeEntry& e : kNatives)
    if (e.porteur == Porteur::Intrinseque && e.nom == nom) ligne = &e;
  if (ligne == nullptr) {
    echouer(u"intrinsèque inconnue %" + std::u16string(nom), n.line, n.col);
    return;
  }
  if (n.list.size() != ligne->arite) {
    echouer(u"intrinsèque %" + std::u16string(nom) + u" : nombre d'arguments différent de son arité", n.line,
            n.col);
    return;
  }
  for (uint32_t a : n.list) expr(a);
  situer(n);
  const uint32_t pc = emettre(Op::CallIntrinsic);
  ecrire_u32(pc + 1, static_cast<uint32_t>(ligne->id));
  if (!echec_) code_[pc + 5] = static_cast<uint8_t>(n.list.size());
}

// ÉPINE GAUCHE BINAIRE ET LOGIQUE, PAR UNE BOUCLE.
void Compilation::binaire(uint32_t id) {
  std::vector<uint32_t> epine;
  uint32_t f = id;
  while (N(f).kind == AstKind::Binary || N(f).kind == AstKind::Logical) {
    epine.push_back(f);
    f = N(f).a;
  }
  expr(f);
  for (size_t i = epine.size(); i-- > 0;) {
    if (echec_) return;
    const AstNode& n = N(epine[i]);
    situer(n);
    if (n.kind == AstKind::Logical) {
      const uint32_t pos = saut(n.op == AstOp::And ? Op::JumpIfFalseKeep : Op::JumpIfTrueKeep);
      expr(n.b);
      recoudre(pos, ici());
    } else {
      const Op op = op_binaire(n.op);
      if (op == Op::kCount) {
        echouer(u"opérateur binaire inattendu (défaut interne du compilateur)", n.line, n.col);
        return;
      }
      expr(n.b);
      situer(n);
      emettre(op);
    }
  }
}

// ÉPINE GAUCHE MEMBRE / INDEXATION / APPEL, PAR UNE BOUCLE. Un maillon dont
// l'englobant est un APPEL qui l'a pour appelé se compile en forme MÉTHODE
// (`this` = l'objet) ; un appelé nom nu passe par GetNameCall.
void Compilation::chaine_gauche(uint32_t id) {
  std::vector<uint32_t> epine;   // [0] = le plus extérieur
  uint32_t f = id;
  while (N(f).kind == AstKind::Member || N(f).kind == AstKind::Index || N(f).kind == AstKind::Call) {
    epine.push_back(f);
    f = N(f).a;
  }
  const bool feuille_appelee = N(epine.back()).kind == AstKind::Call;
  bool eval_direct = false;
  if (feuille_appelee && N(f).kind == AstKind::Ident) {
    situer(N(f));
    emettre_u32(Op::GetNameCall, cst_nom(S(N(f).str)));
    eval_direct = S(N(f).str) == u"eval";
    if (eval_direct && mode_ == CompileMode::Bootstrap) {   // la résolution de l'amorce est statique
      echouer(u"`eval` direct interdit dans l'amorce : sa résolution des noms est statique", N(f).line, N(f).col);
      return;
    }
  } else {
    expr(f);
    if (feuille_appelee) emettre(Op::Undef);
  }
  for (size_t i = epine.size(); i-- > 0;) {
    if (echec_) return;
    const AstNode& n = N(epine[i]);
    const bool appele = i > 0 && N(epine[i - 1]).kind == AstKind::Call;
    situer(n);
    switch (n.kind) {
      case AstKind::Member:
        if (appele) emettre(Op::Dup);
        emettre_u32(Op::GetProp, cst_nom(S(n.str)));
        if (appele) emettre_u8(Op::Insert, 1);   // pile : f o
        break;
      case AstKind::Index:
        if (appele) emettre(Op::Dup);
        expr(n.b);
        situer(n);
        emettre(Op::GetElem);
        if (appele) emettre_u8(Op::Insert, 1);
        break;
      default: {   // Call
        for (uint32_t a : n.list) expr(a);
        situer(n);
        // `eval(x)` : l'appelé est le NOM NU eval, au pied de l'épine.
        const bool direct = eval_direct && i == epine.size() - 1;
        const uint32_t pc = ici();
        arguments(n, direct ? Op::CallEval : Op::Call);
        // LE REFUS NOMMÉ (§12.2) : un appelé `o.nom` laisse son nom à la table
        // latérale, que seule la rédaction d'un message lit (Vm::op_appel).
        if (!direct && !echec_ && N(n.a).kind == AstKind::Member) {
          const uint32_t k = cst_nom(S(N(n.a).str));
          if (!echec_) {
            if (!reserver(noms_appeles_, 1, compte_noms_)) {
              echouer_tas(u"script trop volumineux : son bytecode dépasse le plafond mémoire du moteur");
              return;
            }
            noms_appeles_.emplace_back(pc, k);
          }
        }
        if (appele) emettre(Op::Undef);   // f()() : `this` indéfini
        break;
      }
    }
  }
}

// ÉPINE DROITE DU SINON, PAR UNE BOUCLE.
void Compilation::conditionnelle(uint32_t id) {
  std::vector<uint32_t> fins;
  uint32_t q = id;
  while (N(q).kind == AstKind::Conditional) {
    if (echec_) return;
    const AstNode& n = N(q);
    expr(n.a);
    situer(n);
    const uint32_t sinon = saut(Op::JumpIfFalse);
    expr(n.b);
    fins.push_back(saut(Op::Jump));
    recoudre(sinon, ici());
    q = n.c;
  }
  expr(q);
  for (uint32_t f : fins) recoudre(f, ici());
}

void Compilation::unaire(uint32_t id) {
  const AstNode& n = N(id);
  const AstNode& a = N(n.a);
  switch (n.op) {
    case AstOp::Neg: expr(n.a); situer(n); emettre(Op::Neg); return;
    case AstOp::Plus: expr(n.a); situer(n); emettre(Op::ToNumber); return;
    case AstOp::Not: expr(n.a); situer(n); emettre(Op::Not); return;
    case AstOp::BitNot: expr(n.a); situer(n); emettre(Op::BitNot); return;
    case AstOp::Typeof:
      // `typeof x` sur un nom introuvable rend "undefined" sans lever.
      if (a.kind == AstKind::Ident) {
        emettre_u32(Op::TypeofName, cst_nom(S(a.str)));
      } else {
        expr(n.a);
        situer(n);
        emettre(Op::Typeof);
      }
      return;
    case AstOp::Void: expr(n.a); situer(n); emettre(Op::Pop); emettre(Op::Undef); return;
    case AstOp::Delete:
      if (a.kind == AstKind::Ident) {
        emettre_u32(Op::DeleteName, cst_nom(S(a.str)));
      } else if (a.kind == AstKind::Member) {
        expr(a.a);
        situer(n);
        emettre_u32(Op::DeleteProp, cst_nom(S(a.str)));
      } else if (a.kind == AstKind::Index) {
        expr(a.a);
        expr(a.b);
        situer(n);
        emettre(Op::DeleteElem);
      } else {
        expr(n.a);   // `delete 1` : évalue, rend true
        situer(n);
        emettre(Op::Pop);
        emettre(Op::True);
      }
      return;
    default:
      echouer(u"opérateur unaire inattendu (défaut interne du compilateur)", n.line, n.col);
      return;
  }
}

// `++`/`--`. Le SUFFIXE laisse l'ANCIENNE valeur CONVERTIE (ES5.1 §11.3.1).
void Compilation::mise_a_jour(uint32_t id) {
  const AstNode& n = N(id);
  const AstNode& t = N(n.a);
  const bool suffixe = n.op == AstOp::PostInc || n.op == AstOp::PostDec;
  const Op pas = (n.op == AstOp::PreInc || n.op == AstOp::PostInc) ? Op::Inc : Op::Dec;
  switch (t.kind) {
    case AstKind::Ident: {
      const uint32_t x = cst_nom(S(t.str));
      emettre_u32(Op::GetName, x);
      emettre(Op::ToNumber);
      if (suffixe) emettre(Op::Dup);
      emettre(pas);
      emettre_u32(Op::SetName, x);
      if (suffixe) emettre(Op::Pop);
      return;
    }
    case AstKind::Member: {
      expr(t.a);
      situer(n);
      const uint32_t p = cst_nom(S(t.str));
      emettre(Op::Dup);
      emettre_u32(Op::GetProp, p);
      emettre(Op::ToNumber);
      if (suffixe) {
        emettre(Op::Dup);
        emettre_u8(Op::Insert, 2);   // ancienne o nouvelle
      }
      emettre(pas);
      emettre_u32(Op::SetProp, p);
      if (suffixe) emettre(Op::Pop);
      return;
    }
    case AstKind::Index:
      expr(t.a);
      expr(t.b);
      situer(n);
      emettre(Op::Dup2);
      emettre(Op::GetElem);
      emettre(Op::ToNumber);
      if (suffixe) {
        emettre(Op::Dup);
        emettre_u8(Op::Insert, 3);   // ancienne o k nouvelle
      }
      emettre(pas);
      emettre(Op::SetElem);
      if (suffixe) emettre(Op::Pop);
      return;
    default:
      echouer(u"cible de `++`/`--` invalide", n.line, n.col);
      return;
  }
}

void Compilation::affectation(uint32_t id) {
  const AstNode& n = N(id);
  const AstNode& t = N(n.a);
  const bool simple = n.op == AstOp::Assign;
  const Op op = simple ? Op::kCount : op_binaire(n.op);
  if (!simple && op == Op::kCount) {
    echouer(u"opérateur d'affectation inattendu (défaut interne du compilateur)", n.line, n.col);
    return;
  }
  switch (t.kind) {
    case AstKind::Ident: {
      const uint32_t x = cst_nom(S(t.str));
      if (!simple) emettre_u32(Op::GetName, x);
      expr(n.b);
      situer(n);
      if (!simple) emettre(op);
      emettre_u32(Op::SetName, x);
      return;
    }
    case AstKind::Member: {
      expr(t.a);
      const uint32_t p = cst_nom(S(t.str));
      if (!simple) {
        situer(n);
        emettre(Op::Dup);
        emettre_u32(Op::GetProp, p);
      }
      expr(n.b);
      situer(n);
      if (!simple) emettre(op);
      emettre_u32(Op::SetProp, p);
      return;
    }
    case AstKind::Index:
      expr(t.a);
      expr(t.b);
      if (!simple) {
        situer(n);
        emettre(Op::Dup2);
        emettre(Op::GetElem);
      }
      expr(n.b);
      situer(n);
      if (!simple) emettre(op);
      emettre(Op::SetElem);
      return;
    default:
      echouer(u"cible d'affectation invalide", n.line, n.col);
      return;
  }
}

// --- instructions -------------------------------------------------------------

void Compilation::suite(const std::vector<uint32_t>& instrs) {
  for (uint32_t s : instrs) {
    if (echec_) return;
    instr(s);
  }
}

// UN BLOC : s'il déclare un let/const, ou une fonction LIÉE AU BLOC, un
// maillon déclaratif le temps du bloc.
//
// LES FONCTIONS DE BLOC (annexe B.3.3). Par défaut, une déclaration de
// fonction dans un bloc est REMONTÉE dans la fonction englobante (instr(),
// FunctionDecl). SAUF si un let/const de même nom est déclaré dans une portée
// ouverte entre le bloc et le corps (le bloc lui-même compris) : la remonter
// ferait d'un code valide une redéclaration (`{ function g(){} } let g = 1`).
// Elle reste alors liée DANS SON BLOC : une liaison let posée et initialisée
// à l'entrée du bloc (DeclLexical, Closure, InitLexical), et sa fermeture voit
// les let du bloc.
void Compilation::bloc(const std::vector<uint32_t>& instrs) {
  lexicales_.push_back(noms_lexicaux(instrs));
  std::vector<uint32_t> liees;
  for (uint32_t s : instrs) {
    const AstNode& d = N(s);
    if (d.kind == AstKind::FunctionDecl && d.str != kNone && nom_lexical_ouvert(S(d.str))) {
      liees.push_back(s);
      lies_au_bloc_.insert(s);
    }
  }
  if (lexicales_.back().empty() && liees.empty()) {
    suite(instrs);
    lexicales_.pop_back();
    return;
  }
  emettre(Op::PushBlockScope);
  ouvrir(Controle::Genre::Portee);
  declarer_lexicales(instrs, false);
  std::vector<uint32_t> gabarits;
  for (uint32_t s : liees) {
    situer(N(s));
    const uint32_t pc = emettre(Op::DeclLexical);
    ecrire_u32(pc + 1, cst_nom(S(N(s).str)));
    if (!echec_) code_[pc + 5] = 0;   // let
    gabarits.push_back(nouveau_gabarit(s));
  }
  for (size_t i = 0; i < liees.size(); ++i) {
    situer(N(liees[i]));
    emettre_u32(Op::Closure, gabarits[i]);
    emettre_u32(Op::InitLexical, cst_nom(S(N(liees[i]).str)));
  }
  suite(instrs);
  controles_.pop_back();
  emettre(Op::PopScope);
  lexicales_.pop_back();
}

void Compilation::declaration(uint32_t id) {
  const AstNode& d = N(id);
  for (uint32_t dc : d.list) {
    if (echec_) return;
    const AstNode& x = N(dc);
    situer(x);
    if (d.op == AstOp::Var) {
      ajouter_var(x.str);
      if (x.a == kNone) continue;   // `var a;` : la remontée suffit
      expr(x.a);
      situer(x);
      emettre_u32(Op::SetName, cst_nom(S(x.str)));
      emettre(Op::Pop);
    } else {
      if (x.a == kNone) emettre(Op::Undef);
      else expr(x.a);
      situer(x);
      emettre_u32(Op::InitLexical, cst_nom(S(x.str)));
    }
  }
}

void Compilation::instr(uint32_t id) {
  if (echec_) return;
  const AstNode& n = N(id);
  situer(n);
  switch (n.kind) {
    case AstKind::ExprStmt:
      expr(n.a);
      situer(n);
      emettre(programme_ ? Op::SetCompletion : Op::Pop);
      return;
    case AstKind::VarDecl: declaration(id); return;
    case AstKind::FunctionDecl: {
      // REMONTÉE : rien n'est émis ici, la fonction est liée à l'entrée de
      // l'englobante (ES5.1 §10.5). ⚠️ UNE DÉCLARATION DANS UN BLOC remonte de
      // même dans la fonction englobante : ES5.1 ne la permet pas, c'est un
      // CHOIX DE COMPATIBILITÉ avec le comportement des navigateurs. Sa portée
      // est alors celle de l'englobante, PAS celle du bloc : elle ne voit pas
      // un `let` du bloc (écart avec l'annexe B d'ES2015, au rapport de la
      // tâche 8). SAUF quand un let/const homonyme est ouvert entre le bloc et
      // le corps (annexe B.3.3) : alors bloc() l'a liée DANS SON BLOC, et elle
      // n'est pas remontée.
      if (lies_au_bloc_.count(id) != 0) return;
      // Remontée UNE fois, même si une copie de `finally` repasse ici.
      bool neuf = false;
      const uint32_t g = nouveau_gabarit(id, &neuf);
      if (neuf) gabarits_[g_].fonctions.push_back(g);
      return;
    }
    case AstKind::Block: bloc(n.list); return;
    case AstKind::Empty:
    case AstKind::Debugger: return;
    case AstKind::If: si(id); return;
    case AstKind::For:
    case AstKind::ForIn:
    case AstKind::While:
    case AstKind::DoWhile: boucle(id, {}); return;
    case AstKind::Continue:
    case AstKind::Break: rupture(id); return;
    case AstKind::Return: retour(id); return;
    case AstKind::With:
      if (mode_ == CompileMode::Bootstrap) {   // la résolution de l'amorce est statique
        echouer(u"`with` interdit dans l'amorce : sa résolution des noms est statique", n.line, n.col);
        return;
      }
      expr(n.a);
      situer(n);
      emettre(Op::PushWith);
      ouvrir(Controle::Genre::Portee);
      instr(n.b);
      controles_.pop_back();
      emettre(Op::PopScope);
      return;
    case AstKind::Switch: aiguillage(id, {}); return;
    case AstKind::Labeled: etiquetee(id); return;
    case AstKind::Throw:
      expr(n.a);
      situer(n);
      emettre(Op::Throw);
      return;
    case AstKind::Try: essai(id); return;
    default:
      echouer(u"nœud d'instruction inattendu (défaut interne du compilateur)", n.line, n.col);
      return;
  }
}

// ÉPINE DROITE DES `else if`, PAR UNE BOUCLE.
void Compilation::si(uint32_t id) {
  std::vector<uint32_t> fins;
  uint32_t s = id;
  for (;;) {
    if (echec_) return;
    const AstNode& n = N(s);
    situer(n);
    expr(n.a);
    situer(n);
    const uint32_t sinon = saut(Op::JumpIfFalse);
    instr(n.b);
    if (n.c == kNone) {
      recoudre(sinon, ici());
      break;
    }
    situer(n);
    fins.push_back(saut(Op::Jump));
    recoudre(sinon, ici());
    if (N(n.c).kind != AstKind::If) {
      instr(n.c);
      break;
    }
    s = n.c;
  }
  for (uint32_t f : fins) recoudre(f, ici());
}

void Compilation::etiquetee(uint32_t id) {
  std::vector<std::u16string_view> etiquettes;
  uint32_t s = id;
  while (N(s).kind == AstKind::Labeled) {
    const AstNode& n = N(s);
    const std::u16string_view e = S(n.str);
    for (const Controle& c : controles_)
      for (std::u16string_view x : c.etiquettes)
        if (x == e) {
          echouer(u"étiquette `" + std::u16string(e) + u"` déjà ouverte", n.line, n.col);
          return;
        }
    for (std::u16string_view x : etiquettes)
      if (x == e) {
        echouer(u"étiquette `" + std::u16string(e) + u"` déjà ouverte", n.line, n.col);
        return;
      }
    etiquettes.push_back(e);
    s = n.a;
  }
  switch (N(s).kind) {
    case AstKind::For:
    case AstKind::ForIn:
    case AstKind::While:
    case AstKind::DoWhile: boucle(s, std::move(etiquettes)); return;
    case AstKind::Switch: aiguillage(s, std::move(etiquettes)); return;
    default: break;
  }
  ouvrir(Controle::Genre::Etiquette);
  controles_.back().etiquettes = std::move(etiquettes);
  instr(s);
  fermer_cible(ici(), 0);
}

// Retire la cible au sommet et recoud ses sauts.
void Compilation::fermer_cible(uint32_t sortie, uint32_t suite_cible) {
  const Controle c = std::move(controles_.back());
  controles_.pop_back();
  for (uint32_t p : c.sorties) recoudre(p, sortie);
  for (uint32_t p : c.suites) recoudre(p, suite_cible);
}

void Compilation::boucle(uint32_t id, std::vector<std::u16string_view> etiquettes) {
  const AstNode& n = N(id);
  auto ouvrir_boucle = [&](uint32_t tenues) {
    ouvrir(Controle::Genre::Boucle, tenues);
    controles_.back().etiquettes = etiquettes;
  };
  switch (n.kind) {
    case AstKind::While: {
      const uint32_t debut = ici();
      expr(n.a);
      situer(n);
      const uint32_t fin = saut(Op::JumpIfFalse);
      ouvrir_boucle(0);
      instr(n.b);
      situer(n);
      emettre_u32(Op::Jump, debut);
      recoudre(fin, ici());
      fermer_cible(ici(), debut);
      return;
    }
    case AstKind::DoWhile: {
      const uint32_t debut = ici();
      ouvrir_boucle(0);
      instr(n.b);
      const uint32_t suite_cible = ici();
      expr(n.a);
      situer(n);
      emettre_u32(Op::JumpIfTrue, debut);
      fermer_cible(ici(), suite_cible);
      return;
    }
    case AstKind::For: {
      // `for (let i = …; …; …)` : UN maillon poussé pour la boucle, puis
      // RECOPIÉ (RenewBlockScope) après l'initialisation et AVANT CHAQUE mise
      // à jour -- la liaison PAR ITÉRATION d'ES2015 (§13.7.4.8,
      // CreatePerIterationEnvironment) : une fermeture créée dans le corps
      // garde le maillon de SON tour, et la mise à jour écrit dans la copie.
      // C'est la raison même pour laquelle on écrit `let` dans une boucle. Un
      // `continue` saute à la mise à jour, donc passe par la copie lui aussi.
      // `const` n'a pas de liaison par itération (la norme non plus : rien ne
      // peut la changer d'un tour à l'autre).
      bool lexical = false;
      bool par_iteration = false;
      if (n.a != kNone && N(n.a).kind == AstKind::VarDecl) {
        const std::vector<uint32_t> tete{n.a};
        lexical = declarer_lexicales(tete, true);
        if (lexical) {
          emettre(Op::PushBlockScope);
          ouvrir(Controle::Genre::Portee);
          declarer_lexicales(tete, false);
          lexicales_.push_back(noms_lexicaux(tete));
        }
        declaration(n.a);
        par_iteration = lexical && N(n.a).op == AstOp::Let;
        if (par_iteration) {
          situer(n);
          emettre(Op::RenewBlockScope);
        }
      } else if (n.a != kNone) {
        expr(n.a);
        situer(n);
        emettre(Op::Pop);
      }
      const uint32_t debut = ici();
      uint32_t fin = kNone;
      if (n.b != kNone) {
        expr(n.b);
        situer(n);
        fin = saut(Op::JumpIfFalse);
      }
      ouvrir_boucle(0);
      instr(n.d);
      const uint32_t suite_cible = ici();
      if (par_iteration) {
        situer(n);
        emettre(Op::RenewBlockScope);
      }
      if (n.c != kNone) {
        expr(n.c);
        situer(n);
        emettre(Op::Pop);
      }
      situer(n);
      emettre_u32(Op::Jump, debut);
      if (fin != kNone) recoudre(fin, ici());
      fermer_cible(ici(), suite_cible);
      if (lexical) {
        controles_.pop_back();
        emettre(Op::PopScope);
        lexicales_.pop_back();
      }
      return;
    }
    case AstKind::ForIn: {
      const AstNode& tete = N(n.a);
      bool lexical = false;
      uint32_t nom_lie = kNone;
      if (tete.kind == AstKind::VarDecl) {
        nom_lie = N(tete.list[0]).str;
        lexical = tete.op != AstOp::Var;
        if (!lexical) ajouter_var(nom_lie);
        else lexicales_.push_back({S(nom_lie)});
      }
      expr(n.b);
      situer(n);
      emettre(Op::ForInPrepare);                  // o clés 0
      const uint32_t debut = ici();
      const uint32_t sortie = saut(Op::ForInNext);   // o clés i+1 k
      // La boucle TIENT `o clés i` : un saut qui la TRAVERSE les retire.
      ouvrir_boucle(3);
      if (lexical) {
        // Un maillon PAR ITÉRATION : chaque tour lie une variable neuve.
        emettre(Op::PushBlockScope);
        ouvrir(Controle::Genre::Portee);
        const uint32_t x = cst_nom(S(nom_lie));
        const uint32_t pc = emettre(Op::DeclLexical);
        ecrire_u32(pc + 1, x);
        if (!echec_) code_[pc + 5] = tete.op == AstOp::Const ? 1 : 0;
        emettre_u32(Op::InitLexical, x);
      } else if (nom_lie != kNone || tete.kind == AstKind::Ident) {
        emettre_u32(Op::SetName, cst_nom(S(nom_lie != kNone ? nom_lie : tete.str)));
        emettre(Op::Pop);
      } else if (tete.kind == AstKind::Member) {
        expr(tete.a);                             // k o
        situer(n);
        emettre_u8(Op::Insert, 1);                // o k
        emettre_u32(Op::SetProp, cst_nom(S(tete.str)));
        emettre(Op::Pop);
      } else if (tete.kind == AstKind::Index) {
        expr(tete.a);
        expr(tete.b);                             // k o c
        situer(n);
        emettre_u8(Op::Insert, 2);                // c k o
        emettre_u8(Op::Insert, 2);                // o c k
        emettre(Op::SetElem);
        emettre(Op::Pop);
      } else {
        echouer(u"cible de `for (… in …)` invalide", tete.line, tete.col);
        return;
      }
      instr(n.c);
      if (lexical) {
        controles_.pop_back();
        emettre(Op::PopScope);
        lexicales_.pop_back();
      }
      situer(n);
      emettre_u32(Op::Jump, debut);
      recoudre(sortie, ici());
      fermer_cible(ici(), debut);
      emettre(Op::Pop);
      emettre(Op::Pop);
      emettre(Op::Pop);
      return;
    }
    default:
      echouer(u"boucle inattendue (défaut interne du compilateur)", n.line, n.col);
      return;
  }
}

// `switch` : le discriminant est comparé (===) à chaque `case` DANS L'ORDRE DE
// LA SOURCE, puis `default`. Il est retiré de la pile AVANT les corps, par des
// trampolines : un corps (et un `break`) ne tient donc rien sur la pile.
void Compilation::aiguillage(uint32_t id, std::vector<std::u16string_view> etiquettes) {
  const AstNode& n = N(id);
  expr(n.a);
  situer(n);
  // Les let/const de TOUS les cas partagent UN maillon, poussé AVANT les
  // tests (ES2015 §13.12.11 : les `case` s'évaluent dans le bloc).
  bool lexical = false;
  for (uint32_t c : n.list) lexical = lexical || declarer_lexicales(N(c).list, true);
  if (lexical) {
    emettre(Op::PushBlockScope);
    ouvrir(Controle::Genre::Portee);
    for (uint32_t c : n.list) declarer_lexicales(N(c).list, false);
  }
  lexicales_.emplace_back();
  for (uint32_t c : n.list)
    for (std::u16string_view x : noms_lexicaux(N(c).list)) lexicales_.back().push_back(x);
  std::vector<uint32_t> egal(n.list.size(), kNone);
  for (size_t i = 0; i < n.list.size(); ++i) {
    const AstNode& c = N(n.list[i]);
    if (c.a == kNone) continue;
    emettre(Op::Dup);
    expr(c.a);
    situer(c);
    emettre(Op::StrictEq);
    egal[i] = saut(Op::JumpIfTrue);
  }
  situer(n);
  emettre(Op::Pop);
  const uint32_t vers_defaut = saut(Op::Jump);
  std::vector<uint32_t> trampolines(n.list.size(), kNone);
  for (size_t i = 0; i < n.list.size(); ++i) {
    if (egal[i] == kNone) continue;
    recoudre(egal[i], ici());
    emettre(Op::Pop);
    trampolines[i] = saut(Op::Jump);
  }
  ouvrir(Controle::Genre::Aiguillage);
  controles_.back().etiquettes = std::move(etiquettes);
  bool defaut = false;
  for (size_t i = 0; i < n.list.size(); ++i) {
    const AstNode& c = N(n.list[i]);
    if (c.a == kNone) {
      defaut = true;
      recoudre(vers_defaut, ici());
    } else {
      recoudre(trampolines[i], ici());
    }
    suite(c.list);
  }
  if (!defaut) recoudre(vers_defaut, ici());
  fermer_cible(ici(), 0);
  lexicales_.pop_back();
  if (lexical) {
    controles_.pop_back();
    emettre(Op::PopScope);
  }
}

// try/catch/finally. Le `finally` est compilé DEUX fois sur les chemins
// normaux et exceptionnels, et une fois de plus par saut sortant qui le
// traverse (traverser_un) :
//     TryBegin Lfh ; <try/catch> ; TryEnd ; C ; Jump Lfin
//   Lfh: (exception sur la pile) C ; Throw
//   Lfin:
// Un `return` (ou un saut) DANS le finally l'emporte sur l'exception ou le
// `return` en cours : la copie le compile comme tout autre, et la machine
// (tâche 9) n'a aucun état de complétion à reprendre. Le coût -- du code
// dupliqué, exponentiel pour des finally imbriqués DANS des finally -- est
// borné par le PLAFOND DU TAS : le bytecode y est chargé pendant la
// compilation (reserver()), et le dépasser est une erreur nommée. Les
// fonctions du bloc, elles, ne sont compilées qu'une fois (nouveau_gabarit).
void Compilation::essai(uint32_t id) {
  const AstNode& n = N(id);
  if (n.c == kNone) {
    corps_d_essai(n.a, n.str, n.b);
    return;
  }
  const uint32_t lfh = saut(Op::TryBegin);
  ouvrir(Controle::Genre::Finale);
  controles_.back().finale = n.c;
  controles_.back().lexicales_ouvertes = lexicales_.size();
  controles_.back().catch_ouverts = catch_ouverts_.size();
  corps_d_essai(n.a, n.str, n.b);
  controles_.pop_back();
  situer(n);
  emettre(Op::TryEnd);
  instr(n.c);
  situer(n);
  const uint32_t fin = saut(Op::Jump);
  recoudre(lfh, ici());
  ouvrir(Controle::Genre::Tenue, 1);   // l'exception, relancée après le bloc
  instr(n.c);
  controles_.pop_back();
  situer(n);
  emettre(Op::Throw);
  recoudre(fin, ici());
}

void Compilation::corps_d_essai(uint32_t a, uint32_t param, uint32_t b) {
  if (b == kNone) {
    instr(a);
    return;
  }
  const uint32_t lc = saut(Op::TryBegin);
  ouvrir(Controle::Genre::Essai);
  instr(a);
  controles_.pop_back();
  emettre(Op::TryEnd);
  const uint32_t fin = saut(Op::Jump);
  recoudre(lc, ici());
  situer(N(b));
  emettre_u32(Op::PushCatchScope, cst_nom(S(param)));
  ouvrir(Controle::Genre::Portee);
  catch_ouverts_.push_back(S(param));
  instr(b);
  catch_ouverts_.pop_back();
  controles_.pop_back();
  emettre(Op::PopScope);
  recoudre(fin, ici());
}

// Défait UN contrôle traversé par un saut sortant.
// `tenues_sous` : ce qu'un `return` laisse sur la pile SOUS le niveau de
// l'entrée (sa valeur, plus les valeurs des boucles traversées sans Pop) --
// une copie de `finally` le voit comme une entrée Tenue, et un saut qu'elle
// contient le retire.
void Compilation::traverser_un(size_t i, uint32_t tenues_sous) {
  using G = Controle::Genre;
  switch (controles_[i].genre) {
    case G::Boucle:
    case G::Aiguillage:
    case G::Etiquette:
    case G::Tenue:
      for (uint32_t k = 0; k < controles_[i].tenues; ++k) emettre(Op::Pop);
      return;
    case G::Portee: emettre(Op::PopScope); return;
    case G::Essai: emettre(Op::TryEnd); return;
    case G::Finale: {
      emettre(Op::TryEnd);
      // La COPIE du bloc finally voit la pile des contrôles telle qu'à SON
      // niveau : les entrées au-dessus sont mises de côté, puis remises --
      // celles du dessous gardent les sauts que la copie leur ajoute.
      const uint32_t bloc_finale = controles_[i].finale;
      std::vector<Controle> dessus(std::make_move_iterator(controles_.begin() + static_cast<std::ptrdiff_t>(i)),
                                   std::make_move_iterator(controles_.end()));
      // ... et les PORTÉES telles qu'à l'ouverture du `try` (ronde 2 de 12a) : les
      // let et catch ouverts entre lui et le saut sont fermés pendant la copie --
      // la résolution statique de l'amorce comme l'annexe B.3.3 (nom_lexical_ouvert)
      // ne doivent pas les voir. Une fermeture du bloc, compilée une fois et réutilisée
      // par toutes les copies (gabarit_du_noeud_), a donc toujours l'instantané du `try`.
      const size_t nl = dessus.front().lexicales_ouvertes, nc = dessus.front().catch_ouverts;
      [[maybe_unused]] const size_t prof_lex = lexicales_.size(), prof_catch = catch_ouverts_.size();
      std::vector<std::vector<std::u16string_view>> lex_dessus(
          std::make_move_iterator(lexicales_.begin() + static_cast<std::ptrdiff_t>(nl)),
          std::make_move_iterator(lexicales_.end()));
      lexicales_.resize(nl);
      std::vector<std::u16string_view> catch_dessus(catch_ouverts_.begin() + static_cast<std::ptrdiff_t>(nc),
                                                    catch_ouverts_.end());
      catch_ouverts_.resize(nc);
      controles_.resize(i);
      if (tenues_sous > 0) ouvrir(Controle::Genre::Tenue, tenues_sous);
      instr(bloc_finale);
      if (tenues_sous > 0) controles_.pop_back();
      for (Controle& c : dessus) controles_.push_back(std::move(c));
      for (auto& l : lex_dessus) lexicales_.push_back(std::move(l));
      catch_ouverts_.insert(catch_ouverts_.end(), catch_dessus.begin(), catch_dessus.end());
      // Les push/pop appariés de bloc() et de corps_d_essai() comptent sur cette profondeur.
      assert(lexicales_.size() == prof_lex && catch_ouverts_.size() == prof_catch &&
             "copie de finally : portées compilées non rendues à leur profondeur");
      return;
    }
  }
}

void Compilation::traverser(size_t jusqu_a) {
  for (size_t i = controles_.size(); i-- > jusqu_a + 1;) traverser_un(i);
}

// break / continue, avec ou sans étiquette. Les erreurs PRÉCOCES (ES5.1
// §12.7, §12.8) que l'analyseur ne vérifie pas sont vérifiées ICI.
void Compilation::rupture(uint32_t id) {
  const AstNode& n = N(id);
  const bool est_break = n.kind == AstKind::Break;
  using G = Controle::Genre;
  size_t cible = controles_.size();
  if (n.str == kNone) {
    for (size_t i = controles_.size(); i-- > 0;) {
      const G g = controles_[i].genre;
      if (g == G::Boucle || (est_break && g == G::Aiguillage)) {
        cible = i;
        break;
      }
    }
    if (cible == controles_.size()) {
      echouer(est_break ? u"`break` hors d'une boucle ou d'un `switch`" : u"`continue` hors d'une boucle",
              n.line, n.col);
      return;
    }
  } else {
    const std::u16string_view e = S(n.str);
    for (size_t i = controles_.size(); i-- > 0 && cible == controles_.size();)
      for (std::u16string_view x : controles_[i].etiquettes)
        if (x == e) {
          cible = i;
          break;
        }
    if (cible == controles_.size()) {
      echouer(u"étiquette `" + std::u16string(e) + u"` inconnue", n.line, n.col);
      return;
    }
    if (!est_break && controles_[cible].genre != G::Boucle) {
      echouer(u"`continue " + std::u16string(e) + u"` : l'étiquette `" + std::u16string(e) +
                  u"` ne désigne pas une boucle",
              n.line, n.col);
      return;
    }
  }
  traverser(cible);
  situer(n);
  const uint32_t pos = saut(Op::Jump);
  if (est_break) controles_[cible].sorties.push_back(pos);
  else controles_[cible].suites.push_back(pos);
}

// return : la valeur reste au sommet pendant que les `finally` traversés
// s'exécutent ; les maillons au-dessus du plus bas d'entre eux sont dépilés
// pour que sa copie résolve ses noms dans SA portée. Sans `finally`, la
// machine défait toute la trame : rien à émettre.
void Compilation::retour(uint32_t id) {
  const AstNode& n = N(id);
  if (n.a == kNone) emettre(Op::Undef);
  else expr(n.a);
  using G = Controle::Genre;
  size_t plus_bas = controles_.size();
  for (size_t i = 0; i < controles_.size(); ++i)
    if (controles_[i].genre == G::Finale) {
      plus_bas = i;
      break;
    }
  // La valeur de retour, plus `o clés i` de chaque for-in traversé (que le
  // return ne dépile pas : la machine défait la trame) : tout cela est SOUS
  // une copie de finally, qui doit le savoir pour ses propres sauts.
  uint32_t tenues = 1;
  for (size_t i = controles_.size(); i-- > 0 && plus_bas < controles_.size() && i >= plus_bas;) {
    const G g = controles_[i].genre;
    if (g == G::Portee || g == G::Essai || g == G::Finale) traverser_un(i, tenues);
    else tenues += controles_[i].tenues;
  }
  situer(n);
  emettre(Op::Return);
}

Chunk* Compilation::compiler() {
  if (mode_ == CompileMode::Function) {
    // `new Function(p…, corps)` : la racine est un nœud Function anonyme
    // (AstParser::parse_function_parts). Le gabarit [0] est un programme VIDE,
    // jamais exécuté (`End`) ; la racine mise en file devient le gabarit [1],
    // que Vm::construire_fonction ferme sur la portée GLOBALE.
    FunctionTemplate p;
    p.ligne = 1;
    gabarits_.push_back(std::move(p));
    g_ = 0;
    emettre(Op::End);
    const uint32_t g = nouveau_gabarit(ast_.root);
    assert(g == 1);
    (void)g;
  } else {
    programme();
  }
  // LES CORPS DE FONCTIONS : une FILE, jamais une récursion. Elle grossit
  // pendant qu'on la parcourt (fonctions imbriquées).
  for (size_t k = 0; k < file_.size() && !echec_; ++k) corps_de_fonction(file_[k]);
  if (mode_ == CompileMode::Bootstrap && !echec_) juger_refs_amorce();
  if (echec_) return nullptr;
  rendre();   // new_chunk charge le montant FINAL des mêmes vecteurs
  Chunk* c = h_.new_chunk(std::move(code_), std::move(constantes_), std::move(gabarits_), std::move(lignes_),
                          std::move(noms_appeles_), std::move(motifs_));
  if (c == nullptr) epuise();
  return c;
}

void Compilation::programme() {
  const AstNode& prog = N(ast_.root);
  FunctionTemplate p;
  p.flags = prog.flags;
  if (mode_ == CompileMode::Bootstrap) p.flags |= kFunBuiltin;
  p.ligne = prog.line;
  gabarits_.push_back(std::move(p));
  g_ = 0;
  programme_ = true;   // Program comme Eval : la complétion est le résultat
  // PROGRAM ET EVAL PRODUISENT LE MÊME CODE (décision de la tâche 8, au
  // rapport). Le gabarit [0] porte les `var` et les fonctions remontées du
  // code ; ce n'est PAS le compilateur qui les pose, c'est l'ENTRÉE DE TRAME :
  //   - Program : Vm::eval les pose sur l'objet GLOBAL, NON configurables ;
  //   - Eval    : la machine (CallEval, ou l'eval indirect) les pose dans le
  //     maillon VARIABLE de l'appelant (env_variables) -- ou le global pour
  //     l'indirect --, CONFIGURABLES (ES5.1 §10.5 étape 2) ; jamais dans le
  //     global pour un eval direct.
  // Les let/const de tête vont dans le maillon COURANT de la trame : le
  // maillon lexical partagé du programme, ou le maillon NEUF que la machine
  // pousse pour chaque eval (ils ne fuient pas). Leurs DeclLexical sont émis
  // EN TÊTE du code, avant toute autre instruction : la machine les y lit
  // pour refuser une redéclaration AVANT d'exécuter quoi que ce soit.
  lexicales_.push_back(noms_lexicaux(prog.list));
  declarer_lexicales(prog.list, false);
  suite(prog.list);
  situer(prog);
  emettre(Op::End);
}

}  // namespace

Chunk* Compiler::compile(Heap& h, std::u16string_view source, CompileMode mode, Interrupt& in,
                         CompileError& err) {
  err = CompileError{};
  Ast ast;
  {
    AstParser p(source, mode == CompileMode::Bootstrap);
    ParseError perr;
    if (!p.parse_program(ast, in, perr)) {
      err.message = std::move(perr.message);
      err.line = perr.line;
      err.col = perr.col;
      err.interrupted = perr.interrupted;
      return nullptr;
    }
  }
  Compilation c(h, ast, mode, in, err);
  return c.compiler();
}

Chunk* Compiler::compile_function(Heap& h, std::u16string_view params, std::u16string_view corps,
                                  Interrupt& in, CompileError& err) {
  err = CompileError{};
  Ast ast;
  {
    AstParser p(corps);
    ParseError perr;
    if (!p.parse_function_parts(params, ast, in, perr)) {
      err.message = std::move(perr.message);
      err.line = perr.line;
      err.col = perr.col;
      err.interrupted = perr.interrupted;
      return nullptr;
    }
  }
  Compilation c(h, ast, CompileMode::Function, in, err);
  return c.compiler();
}

}  // namespace sshos::web::js
