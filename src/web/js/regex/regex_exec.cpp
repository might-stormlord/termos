// src/web/js/regex/regex_exec.cpp -- LA MACHINE DE RETOUR ARRIÈRE (§11.3, tâche R2).
// ⚠️ PILE EXPLICITE, JAMAIS LA RÉCURSION (§11.3, la raison du §9) : le dépôt a deux
// SIGSEGV par récursion. UN journal de défaire (captures, registres) et les points
// de choix partagent la MÊME pile : retour_arriere, c'est dépiler en défaisant jusqu'au
// prochain point de choix.
#include <algorithm>
#include <utility>
#include <vector>
#include "web/js/bornes.hpp"
#include "web/js/casse.hpp"
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

enum GenreEntree : uint8_t {
  kChoix,         // pc, a = pos
  kCapture,       // a = case, b = ancienne valeur (int32 relu)
  kRegistre,      // a = registre, b = ancienne valeur
  kCourse,        // RepeatChar gourmand : pc = sortie, a = pos minimale, b = pos courante (> a)
  kCourseLente,   // RepeatChar paresseux : pc = le RepeatChar, a = pos courante, b = itérations
  kRegard,        // LookStart : pc = suite, a = pos, b = 1 positive / 0 négative
};
struct EntreePile { uint8_t genre; uint32_t pc; uint32_t a; uint32_t b; };

// LES ANTÉCÉDENTS DE Canonicalize (R3) : les couples (cu, ch) tels que
// canonicaliser(ch) == cu et ch != cu, triés. Construits UNE fois par processus
// (statique LOCALE de fonction : aucun constructeur global), 65 536 appels.
using Antecedent = std::pair<char16_t, char16_t>;
const std::vector<Antecedent>& antecedents() {
  static const std::vector<Antecedent> t = [] {
    std::vector<Antecedent> v;
    for (uint32_t c = 0; c <= 0xFFFF; ++c) {
      const char16_t cu = canonicaliser(static_cast<char16_t>(c));
      if (cu != c) v.push_back({cu, static_cast<char16_t>(c)});
    }
    std::sort(v.begin(), v.end());
    return v;
  }();
  return t;
}

bool est_mot(char16_t c) {
  return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u'_';
}
bool est_fin_de_ligne(char16_t c) { return c == 0x0A || c == 0x0D || c == 0x2028 || c == 0x2029; }

class MachineMotif {
 public:
  MachineMotif(const RegexProgram& p, std::u16string_view s, Interrupt& in, uint64_t budget, RegexStats* st)
      : p_(p), s_(s), n_(static_cast<uint32_t>(s.size())), in_(in), budget_(budget), stats_(st),
        ci_((p.drapeaux & kRegexIgnoreCase) != 0) {}
  [[nodiscard]] RegexIssue essayer(uint32_t debut, std::vector<int32_t>& captures);

 private:
  // UN PAS : le budget (kMaxBacktrackSteps), puis l'arrêt. Faux : `issue_` dit pourquoi.
  [[nodiscard]] bool pas(uint64_t n = 1) {
    pas_ += n;
    if (pas_ > budget_) { issue_ = RegexIssue::BudgetEpuise; return false; }
    in_.poll();
    if (in_.stopped()) { issue_ = RegexIssue::Interrompu; return false; }
    return true;
  }
  [[nodiscard]] bool pousser(const EntreePile& e) {
    if (pile_.size() >= kMaxBacktrackDepth) { issue_ = RegexIssue::PilePleine; return false; }
    pile_.push_back(e);
    if (stats_ && pile_.size() > stats_->pile_max) stats_->pile_max = pile_.size();
    return true;
  }
  // ÉCRIRE UNE CAPTURE OU UN REGISTRE, c'est D'ABORD journaliser l'ancienne valeur.
  [[nodiscard]] bool capture(uint32_t k, int32_t v) {
    if (caps_[k] == v) return true;
    if (!pousser({kCapture, 0, k, static_cast<uint32_t>(caps_[k])})) return false;
    caps_[k] = v;
    return true;
  }
  [[nodiscard]] bool registre(uint32_t r, uint32_t v) {
    if (!pousser({kRegistre, 0, r, regs_[r]})) return false;
    regs_[r] = v;
    return true;
  }
  // Canonicalize (§15.10.2.8) : l'identité sans le drapeau i (étape 1).
  [[nodiscard]] char16_t canon(char16_t c) const { return ci_ ? canonicaliser(c) : c; }
  // CharacterSetMatcher sous i : « il existe a dans A tel que Canonicalize(a) ==
  // Canonicalize(ch) » -- PAS « Canonicalize(ch) dans A » (D.2 m19 : [^a]/i sur "A").
  [[nodiscard]] bool dans_classe_ci(const RxClasse& k, char16_t c) const;
  [[nodiscard]] bool dans_classe(const RxClasse& k, char16_t c) const;
  [[nodiscard]] bool un_caractere(const RxInstr& m, uint32_t pos) const;
  // RECULER : dépiler en défaisant jusqu'au prochain point de choix, qui pose
  // pc et pos. Faux : plus rien à essayer (PasTrouve), ou `issue_` posée.
  [[nodiscard]] bool retour_arriere(uint32_t& pc, uint32_t& pos);

  const RegexProgram& p_;
  std::u16string_view s_;
  uint32_t n_;
  Interrupt& in_;
  uint64_t budget_;
  RegexStats* stats_;
  bool ci_;
  uint64_t pas_ = 0;
  RegexIssue issue_ = RegexIssue::PasTrouve;
  std::vector<int32_t> caps_;
  std::vector<uint32_t> regs_;
  std::vector<EntreePile> pile_;
};

bool MachineMotif::dans_classe(const RxClasse& k, char16_t c) const {
  const RxPlage* d = p_.plages.data() + k.premiere;
  const RxPlage* f = d + k.n;
  const RxPlage* x = std::upper_bound(d, f, c, [](char16_t v, const RxPlage& r) { return v < r.debut; });
  return x != d && c <= (x - 1)->fin;
}

bool MachineMotif::dans_classe_ci(const RxClasse& k, char16_t c) const {
  const char16_t cc = canonicaliser(c);
  if (canonicaliser(cc) == cc && dans_classe(k, cc)) return true;
  const std::vector<Antecedent>& t = antecedents();
  for (auto it = std::lower_bound(t.begin(), t.end(), Antecedent{cc, 0}); it != t.end() && it->first == cc; ++it)
    if (dans_classe(k, it->second)) return true;
  return false;
}

bool MachineMotif::un_caractere(const RxInstr& m, uint32_t pos) const {
  const char16_t c = s_[pos];
  switch (m.op) {
    case RxOp::Char: return c == m.a;
    case RxOp::CharCI: return canon(c) == m.a;
    case RxOp::Any: return !est_fin_de_ligne(c);
    case RxOp::Class:
      return (ci_ ? dans_classe_ci(p_.classes[m.a], c) : dans_classe(p_.classes[m.a], c)) != (m.b == 1);
    default: return false;   // le compilateur n'émet RepeatChar que devant ces quatre
  }
}

bool MachineMotif::retour_arriere(uint32_t& pc, uint32_t& pos) {
  for (;;) {
    if (pile_.empty()) { issue_ = RegexIssue::PasTrouve; return false; }
    EntreePile& e = pile_.back();
    switch (e.genre) {
      case kCapture: caps_[e.a] = static_cast<int32_t>(e.b); pile_.pop_back(); continue;
      case kRegistre: regs_[e.a] = e.b; pile_.pop_back(); continue;
      case kChoix: pc = e.pc; pos = e.a; pile_.pop_back(); return pas();
      case kCourse:
        // Rendre UN caractère ; la dernière alternative quitte la pile.
        pos = --e.b;
        pc = e.pc;
        if (e.b == e.a) pile_.pop_back();
        return pas();
      case kCourseLente: {
        const RxQuant& q = p_.quants[p_.code[e.pc].a];
        if ((q.max == kRxInfini || e.b < q.max) && e.a < n_ && un_caractere(p_.code[e.pc + 1], e.a)) {
          pos = ++e.a;
          ++e.b;
          pc = e.pc + 2;
          if (q.max != kRxInfini && e.b >= q.max) pile_.pop_back();
          return pas();
        }
        pile_.pop_back();
        continue;
      }
      case kRegard: {
        const EntreePile m = e;
        pile_.pop_back();
        // Le CORPS a échoué en entier : une positive échoue (on continue de
        // retour_arriere), une NÉGATIVE réussit -- position restaurée, et ses captures
        // déjà DÉFAITES par les dépilements ci-dessus (§11.2 point 5).
        if (m.b == 1) continue;
        pc = m.pc;
        pos = m.a;
        return pas();
      }
    }
  }
}

RegexIssue MachineMotif::essayer(uint32_t debut, std::vector<int32_t>& captures) {
  caps_.assign(2 * (static_cast<size_t>(p_.captures) + 1), -1);
  regs_.assign(p_.registres, 0);
  pile_.clear();
  uint32_t pc = 0, pos = debut;
  const bool multiligne = (p_.drapeaux & kRegexMultiline) != 0;
  for (;;) {
    if (!pas()) return issue_;
    const RxInstr& i = p_.code[pc];
    if (stats_) { ++stats_->ops[static_cast<size_t>(i.op)]; stats_->pas = pas_; }
    bool echec = false;
    switch (i.op) {
      case RxOp::Char:
      case RxOp::CharCI:
      case RxOp::Any:
      case RxOp::Class:
        if (pos < n_ && un_caractere(i, pos)) { ++pos; ++pc; } else { echec = true; }
        break;
      case RxOp::Bol:
        if (pos == 0 || (multiligne && est_fin_de_ligne(s_[pos - 1]))) ++pc; else echec = true;
        break;
      case RxOp::Eol:
        if (pos == n_ || (multiligne && est_fin_de_ligne(s_[pos]))) ++pc; else echec = true;
        break;
      case RxOp::WordB:
      case RxOp::NotWordB: {
        const bool a = pos > 0 && est_mot(s_[pos - 1]);
        const bool b = pos < n_ && est_mot(s_[pos]);
        if ((a != b) == (i.op == RxOp::WordB)) ++pc; else echec = true;
        break;
      }
      case RxOp::Backref: {
        const int32_t d = caps_[2 * i.a], f = caps_[2 * i.a + 1];
        if (d < 0 || f < 0) { ++pc; break; }   // capture undefined : le VIDE (§11.2 point 4)
        const uint32_t len = static_cast<uint32_t>(f - d);
        if (len > n_ - pos) { echec = true; break; }
        if (!pas(len)) return issue_;
        for (uint32_t k = 0; k < len && !echec; ++k)
          echec = canon(s_[static_cast<uint32_t>(d) + k]) != canon(s_[pos + k]);
        if (!echec) { pos += len; ++pc; }
        break;
      }
      case RxOp::Split:
        if (!pousser({kChoix, pc + i.b, pos, 0})) return issue_;
        ++pc;
        break;
      case RxOp::Jump: pc += i.b; break;
      case RxOp::Save:
        if (!capture(i.a, static_cast<int32_t>(pos))) return issue_;
        ++pc;
        break;
      case RxOp::RepeatInit:
        if (!registre(p_.quants[i.a].compteur, 0)) return issue_;
        ++pc;
        break;
      case RxOp::RepeatStart: {
        const RxQuant& q = p_.quants[i.a];
        const uint32_t k = regs_[q.compteur];
        const uint32_t sortie = pc + i.b;
        if (q.max != kRxInfini && k >= q.max) { pc = sortie; break; }   // max atteint : c(x)
        if (k < q.min) { ++pc; break; }                                  // min pas atteint : m(xr, d)
        if (q.gourmand) {                                                // m(xr, d), PUIS c(x)
          if (!pousser({kChoix, sortie, pos, 0})) return issue_;
          ++pc;
        } else {                                                         // c(x), PUIS m(xr, d)
          if (!pousser({kChoix, pc + 1, pos, 0})) return issue_;
          pc = sortie;
        }
        break;
      }
      case RxOp::RepeatEnter: {
        // RepeatMatcher étapes 3-4 : les captures de l'ATOME remises à undefined
        // À CHAQUE ITÉRATION (§11.2 point 1), et la position de départ retenue
        // pour le test du vide de RepeatEnd.
        const RxQuant& q = p_.quants[i.a];
        if (!registre(q.position, pos)) return issue_;
        for (uint32_t c = q.cap_debut; c < q.cap_fin; ++c)
          if (!capture(c, -1)) return issue_;
        ++pc;
        break;
      }
      case RxOp::RepeatEnd: {
        // La continuation d de RepeatMatcher, étape 1 : une itération VIDE, une
        // fois le minimum atteint, ÉCHOUE (§11.2 point 2) -- sinon /(a*)*/ boucle.
        const RxQuant& q = p_.quants[i.a];
        const uint32_t k = regs_[q.compteur];
        if (k >= q.min && pos == regs_[q.position]) { echec = true; break; }
        if (!registre(q.compteur, k + 1)) return issue_;
        pc += i.b;
        break;
      }
      case RxOp::RepeatChar: {
        // UNE COURSE SUR UN ATOME À UN CARACTÈRE : une entrée de pile pour toute
        // la course, pas une par caractère -- `.*` sur 8 Mi unités tient en UNE.
        const RxQuant& q = p_.quants[i.a];
        const RxInstr& m = p_.code[pc + 1];
        uint32_t k = 0;
        const uint32_t but = q.gourmand ? q.max : q.min;
        while ((but == kRxInfini || k < but) && pos + k < n_ && un_caractere(m, pos + k)) {
          ++k;
          if (!pas()) return issue_;
        }
        if (k < q.min) { echec = true; break; }
        if (q.gourmand) {
          if (k > q.min && !pousser({kCourse, pc + 2, pos + q.min, pos + k})) return issue_;
        } else if (q.max == kRxInfini || k < q.max) {
          if (!pousser({kCourseLente, pc, pos + k, k})) return issue_;
        }
        pos += k;
        pc += 2;
        break;
      }
      case RxOp::LookStart:
        if (!pousser({kRegard, pc + i.b, pos, i.a})) return issue_;
        ++pc;
        break;
      case RxOp::LookEnd: {
        // Le corps a RÉUSSI. La marque est l'entrée kRegard la plus haute : une
        // anticipation intérieure est déjà RÉSOLUE (retirée) quand on arrive ici.
        size_t m = pile_.size();
        while (pile_[--m].genre != kRegard) {}
        const EntreePile marque = pile_[m];
        if (marque.b == 1) {
          // (?=…) RÉUSSIE : ATOMIQUE (§11.2 point 6) -- ses points de choix sont
          // JETÉS, mais son JOURNAL est GARDÉ : ses captures survivent (point 5)
          // et un retour arrière plus bas doit encore pouvoir les défaire.
          size_t w = m;
          for (size_t r = m + 1; r < pile_.size(); ++r)
            if (pile_[r].genre == kCapture || pile_[r].genre == kRegistre) pile_[w++] = pile_[r];
          pile_.resize(w);
          pos = marque.a;
          ++pc;
        } else {
          // (?!…) dont le corps a réussi : elle ÉCHOUE. Tout ce qu'a fait le
          // corps est DÉFAIT, marque comprise, puis on recule plus bas.
          while (pile_.size() > m) {
            const EntreePile& e = pile_.back();
            if (e.genre == kCapture) caps_[e.a] = static_cast<int32_t>(e.b);
            else if (e.genre == kRegistre) regs_[e.a] = e.b;
            pile_.pop_back();
          }
          echec = true;
        }
        break;
      }
      case RxOp::Match:
        caps_[0] = static_cast<int32_t>(debut);
        caps_[1] = static_cast<int32_t>(pos);
        captures = caps_;
        return RegexIssue::Trouve;
      case RxOp::kCount: break;
    }
    if (echec && !retour_arriere(pc, pos)) return issue_;
  }
}

}  // namespace

RegexIssue regex_search(const RegexProgram& p, std::u16string_view sujet, size_t depuis, size_t jusqu_a,
                        Interrupt& in, uint64_t budget, std::vector<int32_t>& captures, RegexStats* stats) {
  MachineMotif m(p, sujet, in, budget, stats);
  for (size_t i = depuis; i <= jusqu_a; ++i) {
    const RegexIssue r = m.essayer(static_cast<uint32_t>(i), captures);
    if (r != RegexIssue::PasTrouve) return r;
  }
  return RegexIssue::PasTrouve;
}

}  // namespace sshos::web::js
