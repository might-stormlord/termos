// LE FUZZ DU MOTIF, DE L'ANALYSEUR À LA MACHINE (satellite RegExp, tâche R6a ;
// §24.6 de la spec : « la cible la plus rentable du jalon, parce que son
// analyseur est neuf et son espace d'entrée petit »). Patron de
// test_web_html_fuzz.cpp (TERMOS_FUZZ_ITERS, défaut 2 000 ; un échec imprime SA
// GRAINE), SANS html_oracles.hpp (il inclut web/dom : interdit à un test js) --
// un xorshift local, graine écrite en dur. N'inclut que harness.hpp et
// js_eval.hpp (qui inclut web/js/js.hpp).
//
// ⚠️ LA Vm DE L'ORACLE 3 EST PARTAGÉE par tous les tirages du cas : un échec qui
// dépend de son état accumulé (une collecte, une croissance du tas à un moment
// précis) ne se rejoue PAS par TERMOS_FUZZ_SEED, qui part d'une Vm neuve. Chaque
// échec imprime donc aussi l'INDICE d'itération : TERMOS_FUZZ_ITERS=indice+1
// rejoue la suite entière jusqu'à lui.
//
// PilePleine reste hors d'atteinte, et c'est voulu : kMaxBacktrackDepth (1 Mi
// entrées) est une constante, pas un paramètre de regex_search ; l'atteindre
// demanderait un sujet de l'ordre du million d'unités. R2 a son cas.
//
// REJOUER UNE GRAINE SEULE : TERMOS_FUZZ_SEED=0x… build-debug/termos_tests
//   web_js_regex_fuzz_holds_on_every_drawn_pattern
// Un PLANTAGE (SIGSEGV, abort, rapport ASan) imprime aussi la graine en cours :
// un gestionnaire de signal sur pile de secours et, sous ASan, le rappel de mort.
#include <signal.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

#include "harness.hpp"
#include "js_eval.hpp"

using namespace sshos::web;
using namespace sshos::web::js;

// Fourni par le moteur d'exécution d'ASan quand il est lié, nul sinon (faible).
extern "C" void __sanitizer_set_death_callback(void (*)(void)) __attribute__((weak));

namespace {

size_t iterations() {
  if (const char* e = ::getenv("TERMOS_FUZZ_ITERS")) {
    const long n = std::strtol(e, nullptr, 10);
    if (n > 0) return static_cast<size_t>(n);
  }
  return 2000;
}

// xorshift64* : LOCAL, sans dépendance au fuzz HTML.
struct Alea {
  uint64_t s;
  uint64_t suivant() {
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
  }
  uint32_t sous(uint32_t n) { return static_cast<uint32_t>(suivant() % n); }
};

// ---------------------------------------------------------------------------
// LA GRAINE SURVIT AU PLANTAGE. Un fuzz qui meurt sans dire sur quel tirage ne
// se rejoue pas (étape 4 a du brief : retirer la borne de profondeur DOIT
// planter, et la graine imprimée DOIT rejouer le plantage seule). Tout ce qui
// suit est sûr en contexte de signal : aucune allocation, write(2) seul.
// ---------------------------------------------------------------------------
volatile uint64_t g_graine = 0;
volatile sig_atomic_t g_arme = 0;
struct sigaction g_avant_segv;
struct sigaction g_avant_abrt;
struct sigaction g_avant_bus;
alignas(16) char g_pile_secours[64 * 1024];

void ecrire_graine() {
  if (!g_arme) return;
  char b[96];
  const char tete[] = "\n  [fuzz/regex] PLANTAGE sur la graine 0x";
  size_t n = 0;
  for (const char* c = tete; *c; ++c) b[n++] = *c;
  const uint64_t g = g_graine;
  for (int d = 60; d >= 0; d -= 4) b[n++] = "0123456789abcdef"[(g >> d) & 0xF];
  b[n++] = '\n';
  ssize_t ignore = ::write(2, b, n);
  (void)ignore;
}

void sur_signal(int sig) {
  ecrire_graine();
  g_arme = 0;
  // L'ANCIEN gestionnaire reprend la main : au retour, la faute se reproduit
  // (SIGSEGV) ou abort() relance (SIGABRT) -- le rapport d'ASan, le cas échéant,
  // suit la graine.
  if (sig == SIGSEGV) ::sigaction(SIGSEGV, &g_avant_segv, nullptr);
  if (sig == SIGABRT) ::sigaction(SIGABRT, &g_avant_abrt, nullptr);
  if (sig == SIGBUS) ::sigaction(SIGBUS, &g_avant_bus, nullptr);
  // Un signal ENVOYÉ (kill, raise) ne se reproduit pas de lui-même : le relancer.
  // Bloqué pendant ce gestionnaire, il reste en attente et va à l'ancien au retour.
  ::raise(sig);
}

// RESTAURE TOUT, MÊME SI UN REQUIRE REND TÔT : les cas suivants tournent dans le
// même processus ouvrier (tests/main.cpp).
struct GardeGraine {
  stack_t pile_avant{};
  bool pile_posee = false;
  GardeGraine() {
    stack_t actuelle{};
    if (::sigaltstack(nullptr, &actuelle) == 0 && (actuelle.ss_flags & SS_DISABLE)) {
      stack_t neuve{};
      neuve.ss_sp = g_pile_secours;
      neuve.ss_size = sizeof g_pile_secours;
      pile_posee = ::sigaltstack(&neuve, &pile_avant) == 0;
    }
    struct sigaction sa {};
    sa.sa_handler = sur_signal;
    ::sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_ONSTACK;
    ::sigaction(SIGSEGV, &sa, &g_avant_segv);
    ::sigaction(SIGABRT, &sa, &g_avant_abrt);
    ::sigaction(SIGBUS, &sa, &g_avant_bus);
    if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(ecrire_graine);
    g_arme = 1;
  }
  ~GardeGraine() {
    g_arme = 0;
    if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(nullptr);
    ::sigaction(SIGSEGV, &g_avant_segv, nullptr);
    ::sigaction(SIGABRT, &g_avant_abrt, nullptr);
    ::sigaction(SIGBUS, &g_avant_bus, nullptr);
    if (pile_posee) ::sigaltstack(&pile_avant, nullptr);
  }
  GardeGraine(const GardeGraine&) = delete;
  GardeGraine& operator=(const GardeGraine&) = delete;
};

// ---------------------------------------------------------------------------
// LE GÉNÉRATEUR, CONSCIENT DE LA STRUCTURE : des octets au hasard
// n'atteindraient jamais un LookEnd dans une répétition.
// ---------------------------------------------------------------------------
const char16_t* const kFragments[] = {
    u"a", u"b", u".", u"^", u"$", u"\\b", u"\\B", u"\\d", u"\\W", u"\\s", u"\\1", u"\\2", u"\\10", u"\\0",
    u"\\x4", u"\\u00e9", u"\\c", u"\\$", u"[", u"[^", u"]", u"-", u"[a-c]", u"[\\b]", u"[b-a]", u"(", u"(?:",
    u"(?=", u"(?!", u")", u"|", u"*", u"+", u"?", u"*?", u"{", u"}", u"{2}", u"{0,3}", u"{2,1}",
    u"{99999999999}", u"é", u"ß", u"\u0130",   // İ, I POINT EN CHEF
    nullptr,   // un caractère ASCII tiré
};
constexpr uint32_t kNbFragments = sizeof(kFragments) / sizeof(kFragments[0]);

const char16_t* const kDrapeaux[] = {u"", u"g", u"i", u"m", u"gim", u"x", u"gg"};
const char16_t kUnitesSujet[] = {u'a', u'b', u'A', u'é', u'É', u'ß', u'ſ', u'\u212A' /* K, SIGNE KELVIN */, u'\n', u' '};

std::u16string fragment(Alea& r) {
  const char16_t* f = kFragments[r.sous(kNbFragments)];
  if (f) return f;
  return std::u16string(1, static_cast<char16_t>(0x20 + r.sous(0x5F)));
}

struct Tirage {
  std::u16string motif;
  std::u16string drapeaux;
  std::u16string sujet;
  bool repete = false;
  bool par_la_vm = false;
};

bool est(const std::u16string& f, std::initializer_list<std::u16string_view> l) {
  for (std::u16string_view x : l)
    if (f == x) return true;
  return false;
}

// UN MOTIF ÉQUILIBRÉ, des MÊMES fragments. ⚠️ RÉÉQUILIBRAGE MESURÉ : la seule
// concaténation de fragments rendait 1 872 refus sur 2 000 tirages (6 % de
// compilés : 29 Trouve, 0 Save, 0 Repeat*, 0 Backref, 0 LookEnd -- un fuzz de
// l'analyseur, pas de la machine). Ici : une parenthèse ne se ferme que si elle
// est ouverte et toutes sont fermées à la fin ; une classe ouverte reçoit 0 à 3
// membres puis `]` ; un quantificateur ne suit qu'un atome ; les deux fragments
// TOUJOURS refusés ({2,1}, [b-a]) ne passent qu'une fois sur huit.
std::u16string motif_equilibre(Alea& r, uint32_t n) {
  std::u16string m;
  uint32_t ouvertes = 0;
  bool atome = false;
  for (uint32_t i = 0; i < n; ++i) {
    std::u16string f = fragment(r);
    if (est(f, {u"{2,1}", u"[b-a]"}) && r.sous(8) != 0) f = fragment(r);
    if (f == u")") {
      if (ouvertes == 0) continue;
      --ouvertes;
      m += f;
      atome = true;
    } else if (est(f, {u"(", u"(?:", u"(?=", u"(?!"})) {
      ++ouvertes;
      m += f;
      atome = false;
    } else if (est(f, {u"[", u"[^"})) {
      m += f;
      for (uint32_t j = r.sous(4); j > 0; --j) {
        std::u16string x = fragment(r);
        // Un membre : ni `]` (fermerait), ni `\` nu au bout, ni un groupe.
        if (x.size() == 1 && (x[0] == u']' || x[0] == u'\\' || x[0] == u'[')) x = u"a";
        if (x[0] == u'(' || x[0] == u'[' || x[0] == u'{') x = u"-";
        m += x;
      }
      m += u']';
      atome = true;
    } else if (est(f, {u"*", u"+", u"?", u"*?", u"{2}", u"{0,3}", u"{2,1}", u"{99999999999}"})) {
      if (!atome) continue;
      m += f;
      atome = false;
    } else if (est(f, {u"^", u"$", u"\\b", u"\\B", u"|"})) {
      m += f;
      atome = false;
    } else {
      m += f;
      atome = true;
    }
  }
  m.append(ouvertes, u')');
  return m;
}

Tirage tirer(Alea& r) {
  Tirage t;
  if (r.sous(50) == 0) {
    // LES DEUX BORNES D'ENTRÉE : 300 `(` passent la profondeur (256), 70 000
    // unités passent la taille (65 536).
    t.repete = true;
    const std::u16string f = fragment(r);
    const uint32_t n = 300 + r.sous(70'000 - 300 + 1);
    t.motif.reserve(f.size() * n);
    for (uint32_t i = 0; i < n; ++i) t.motif += f;
  } else if (r.sous(4) == 0) {
    // BRUT, une fois sur quatre : la concaténation nue, qui fuzze les REFUS.
    const uint32_t n = 1 + r.sous(40);
    for (uint32_t i = 0; i < n; ++i) t.motif += fragment(r);
  } else {
    t.motif = motif_equilibre(r, 1 + r.sous(40));
  }
  t.drapeaux = kDrapeaux[r.sous(std::size(kDrapeaux))];
  const uint32_t n = r.sous(65);
  for (uint32_t i = 0; i < n; ++i) t.sujet += kUnitesSujet[r.sous(std::size(kUnitesSujet))];
  t.par_la_vm = r.sous(10) == 0;
  return t;
}

// Le motif ÉCHAPPÉ pour un message (tronqué : 70 000 unités ne s'impriment pas,
// la graine les rejoue).
std::string echappe(std::u16string_view s) {
  std::string r;
  const size_t n = s.size() < 160 ? s.size() : 160;
  for (size_t i = 0; i < n; ++i) {
    const char16_t c = s[i];
    if (c >= 0x20 && c < 0x7F && c != u'\\') { r += static_cast<char>(c); continue; }
    if (c == u'\\') { r += "\\\\"; continue; }
    char b[8];
    std::snprintf(b, sizeof b, "\\u%04x", static_cast<unsigned>(c));
    r += b;
  }
  if (n < s.size()) r += "… (" + std::to_string(s.size()) + " unités)";
  return r;
}

// Une chaîne JS entre apostrophes : tout ce qui n'est pas alphanumérique en \uXXXX.
std::u16string litteral_js(std::u16string_view s) {
  std::u16string r = u"'";
  for (char16_t c : s) {
    if ((c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9')) { r += c; continue; }
    static const char16_t kHex[] = u"0123456789abcdef";
    r += u"\\u";
    for (int d = 12; d >= 0; d -= 4) r += kHex[(c >> d) & 0xF];
  }
  return r + u"'";
}

const char* nom_issue(RegexIssue i) {
  switch (i) {
    case RegexIssue::Trouve: return "Trouve";
    case RegexIssue::PasTrouve: return "PasTrouve";
    case RegexIssue::Interrompu: return "Interrompu";
    case RegexIssue::BudgetEpuise: return "BudgetEpuise";
    case RegexIssue::PilePleine: return "PilePleine";
  }
  return "?";
}

bool suspend(RegexIssue i) {
  return i == RegexIssue::BudgetEpuise || i == RegexIssue::PilePleine || i == RegexIssue::Interrompu;
}

constexpr uint64_t kBudget = 200'000;
constexpr size_t kConsultations = 4096;   // l'Interrupt s'arrête à la 4 096e
constexpr size_t kMotifVmMax = 4096;      // au-delà, la source JS échappée serait énorme
// La SENTINELLE des captures : regex_search n'écrit que sur Trouve (§11.5).
const std::vector<int32_t>& sentinelle() {
  static const std::vector<int32_t> s{-7, -7, -7};
  return s;
}

struct Comptes {
  size_t tirages = 0, repetes = 0;
  size_t compiles = 0, refuses = 0, interrompus_compil = 0;
  std::array<size_t, 5> issues{};
  size_t oracle2_tenus = 0, oracle2_suspendus = 0;
  size_t sondes = 0, recherches_coupees = 0, compil_coupees = 0;
  size_t vm = 0, vm_ecartes = 0, vm_valeur = 0, vm_null = 0, vm_croises = 0;
  size_t vm_syntax = 0, vm_type = 0, vm_error = 0;
};

// UN TIRAGE : les trois oracles. `vm` sert à l'oracle 3, `st` compte les instructions.
void un_tirage(uint64_t graine, size_t it, Alea& r, Vm& vm, Comptes& k, RegexStats& st) {
  const Tirage t = tirer(r);
  ++k.tirages;
  if (t.repete) ++k.repetes;
  const auto contexte = [&] {
    char g[32];
    std::snprintf(g, sizeof g, "0x%016llx", static_cast<unsigned long long>(graine));
    const std::string indice = it == SIZE_MAX ? std::string("rejeu seul") : "itération " + std::to_string(it);
    return std::string("graine ") + g + " (" + indice + ")\n       motif = /" + echappe(t.motif) + "/" + jstest::en_utf8(t.drapeaux) +
           "\n       sujet = \"" + echappe(t.sujet) + "\"";
  };

  // UN Interrupt PAR TIRAGE, partagé par la compilation et toutes les recherches,
  // arrêté à sa 4 096e consultation (le brief). ⚠️ IL NE S'ARRÊTE JAMAIS EN
  // PRATIQUE : poll() ne consulte la source qu'un passage sur kPollInterval (256),
  // le seuil vaut donc 4 096 x 256 = 1 048 576 poll, quand une recherche est
  // plafonnée à 200 000 pas et qu'un tirage en fait au plus 66 -- mesuré : 0 arrêt
  // sur 200 000 tirages. LES ARRÊTS SONT ATTEINTS PAR LES SONDES COUPÉES plus bas.
  size_t consultations = 0;
  Interrupt in([&] { return ++consultations >= kConsultations; });

  // ORACLE 1 : ne pas planter, ne pas boucler -- une issue NOMMÉE.
  RegexProgram p;
  std::u16string err;
  const RegexCompil c = regex_compile(t.motif, t.drapeaux, in, p, err);

  // LA SONDE COUPÉE, un tirage sur quatre, choisie PAR LA GRAINE sans consommer
  // `r` (les graines publiées restent valides). Un Interrupt dont la source rend
  // toujours vrai, DÉPHASÉ par des poll() à vide jusqu'à `pas_avant` (1 à 16)
  // poll de sa consultation : c'est le déphasage, pas un seuil bas, qui rend
  // l'arrêt atteignable (le grain de 256 poll est plus gros que la plupart des
  // recherches sur 64 unités).
  const bool sonde = graine % 4 == 0;
  const size_t pas_avant = 1 + (graine >> 3) % 16;
  const auto coupe = [&](Interrupt& ic) {
    for (size_t i = 0; i < Interrupt::kPollInterval - pas_avant; ++i) ic.poll();
  };
  if (sonde) {
    // LA COMPILATION COUPÉE : `in.poll()` à chaque unité lue -- Interrompue sur
    // tout motif analysé de plus de `pas_avant` unités ; sinon, la même issue.
    Interrupt ic([] { return true; });
    coupe(ic);
    RegexProgram pc;
    std::u16string ec;
    const RegexCompil cc = regex_compile(t.motif, t.drapeaux, ic, pc, ec);
    if (cc == RegexCompil::Interrompue) ++k.compil_coupees;
    else if (cc != c || ec != err)
      th::fail(__FILE__, __LINE__, "O1 : la compilation coupée diffère de la compilation entière, " + contexte());
  }
  RegexIssue issue = RegexIssue::Interrompu;
  int32_t k_trouve = -1;
  switch (c) {
    case RegexCompil::Syntaxe:
      ++k.refuses;
      if (err.empty()) th::fail(__FILE__, __LINE__, "O1 : Syntaxe au message VIDE, " + contexte());
      break;
    case RegexCompil::Interrompue: ++k.interrompus_compil; break;
    case RegexCompil::Ok: {
      ++k.compiles;
      const size_t n = t.sujet.size();
      std::vector<int32_t> caps = sentinelle();
      issue = regex_search(p, t.sujet, 0, n, in, kBudget, caps, &st);
      ++k.issues[static_cast<size_t>(issue)];
      // LA RECHERCHE COUPÉE (§11.5) : Interrompu n'a RIEN écrit ; sinon, le même résultat.
      if (sonde) {
        ++k.sondes;
        Interrupt ic([] { return true; });
        coupe(ic);
        std::vector<int32_t> ci = sentinelle();
        const RegexIssue ii = regex_search(p, t.sujet, 0, n, ic, kBudget, ci, nullptr);
        if (ii == RegexIssue::Interrompu) {
          ++k.recherches_coupees;
          if (ci != sentinelle()) th::fail(__FILE__, __LINE__, "O1 : coupée ET captures écrites, " + contexte());
        } else if (ii != issue || ci != caps) {
          th::fail(__FILE__, __LINE__, std::string("O1 : la recherche coupée rend ") + nom_issue(ii) +
                                           ", l'entière " + nom_issue(issue) + ", " + contexte());
        }
      }
      if (issue != RegexIssue::Trouve) {
        if (caps != sentinelle())
          th::fail(__FILE__, __LINE__, std::string("O1 : captures écrites sur ") + nom_issue(issue) + ", " + contexte());
        break;
      }
      // La forme de exec : 2 (captures + 1) cases, chaque paire indéfinie ou dans le sujet.
      bool forme = caps.size() == 2 * (static_cast<size_t>(p.captures) + 1) && caps[0] >= 0 && caps[1] >= caps[0] &&
                   static_cast<size_t>(caps[1]) <= n;
      for (size_t i = 2; forme && i < caps.size(); i += 2)
        forme = (caps[i] == -1 && caps[i + 1] == -1) ||
                (caps[i] >= 0 && caps[i + 1] >= caps[i] && static_cast<size_t>(caps[i + 1]) <= n);
      if (!forme) {
        th::fail(__FILE__, __LINE__, "O1 : captures mal formées, " + contexte());
        break;
      }
      // ORACLE 2 : l'ancrage est cohérent avec la recherche.
      const size_t kt = static_cast<size_t>(caps[0]);
      k_trouve = caps[0];
      bool suspendu = false;
      std::vector<int32_t> ancre = sentinelle();
      const RegexIssue en_k = regex_search(p, t.sujet, kt, kt, in, kBudget, ancre, &st);
      if (suspend(en_k)) {
        suspendu = true;
      } else if (en_k != RegexIssue::Trouve || ancre != caps) {
        th::fail(__FILE__, __LINE__,
                 "O2 : l'essai ancré en " + std::to_string(kt) + " rend " + nom_issue(en_k) +
                     (en_k == RegexIssue::Trouve ? " avec d'autres captures" : "") + ", " + contexte());
      }
      for (size_t j = 0; j < kt && !suspendu; ++j) {
        std::vector<int32_t> avant = sentinelle();
        const RegexIssue en_j = regex_search(p, t.sujet, j, j, in, kBudget, avant, &st);
        if (suspend(en_j)) { suspendu = true; break; }
        if (en_j != RegexIssue::PasTrouve || avant != sentinelle()) {
          th::fail(__FILE__, __LINE__,
                   "O2 : l'essai ancré en " + std::to_string(j) + " < " + std::to_string(kt) + " rend " +
                       nom_issue(en_j) + (avant != sentinelle() ? " et ÉCRIT les captures" : "") + ", " + contexte());
          break;
        }
      }
      ++(suspendu ? k.oracle2_suspendus : k.oracle2_tenus);
      break;
    }
  }

  // ORACLE 3 : de bout en bout, par la Vm, une fois sur dix.
  if (!t.par_la_vm) return;
  if (t.motif.size() > kMotifVmMax) { ++k.vm_ecartes; return; }
  ++k.vm;
  const std::u16string src = u"var r; try { var m = new RegExp(" + litteral_js(t.motif) + u", " +
                             litteral_js(t.drapeaux) + u").exec(" + litteral_js(t.sujet) +
                             u"); r = m === null ? 'null' : '' + m.index } catch (e) { r = 'E:' + e.name } r";
  Interrupt libre;
  const Completion fin = vm.eval(src, libre);
  if (fin.kind != Completion::Kind::Normal) {
    const char* nk = fin.kind == Completion::Kind::Throw ? "Throw" : fin.kind == Completion::Kind::Abort ? "Abort" : "Interrupted";
    th::fail(__FILE__, __LINE__, std::string("O3 : la Vm rend ") + nk + " (cause " +
                                     std::to_string(static_cast<int>(fin.cause)) + "), " + contexte());
    return;
  }
  const std::string v = jstest::texte(fin.value);
  if (v.rfind("E:", 0) == 0) {
    if (v == "E:SyntaxError") ++k.vm_syntax;
    else if (v == "E:TypeError") ++k.vm_type;
    else if (v == "E:Error") ++k.vm_error;
    else th::fail(__FILE__, __LINE__, "O3 : exception " + v + " hors de {SyntaxError, TypeError, Error}, " + contexte());
  } else if (v == "null") {
    ++k.vm_null;
  } else {
    ++k.vm_valeur;
  }
  // LE CROISEMENT, bon marché : la Vm et la feuille ont le même budget. Le garde
  // qui suit ne sert qu'à la lettre : l'Interrupt partagé ne coupe jamais la
  // feuille en pratique (voir plus haut) ; les sondes coupées ont leurs propres
  // Interrupt et ne changent ni `c` ni `issue`.
  if (c == RegexCompil::Interrompue || (c == RegexCompil::Ok && issue == RegexIssue::Interrompu)) return;
  std::string attendu;
  if (c == RegexCompil::Syntaxe) attendu = "E:SyntaxError";
  else if (issue == RegexIssue::Trouve) attendu = std::to_string(k_trouve);
  else if (issue == RegexIssue::PasTrouve) attendu = "null";
  else attendu = "E:Error";
  ++k.vm_croises;
  if (v != attendu)
    th::fail(__FILE__, __LINE__, "O3 : la Vm rend " + v + ", la feuille " + attendu + ", " + contexte());
}

}  // namespace

TEST(web_js_regex_fuzz_holds_on_every_drawn_pattern) {
  GardeGraine garde;
  Heap h;
  Vm vm(h);
  vm.set_max_steps_for_tests(200'000);
  vm.set_regex_step_budget_for_tests(kBudget);
  Comptes k;
  RegexStats st;

  // UNE GRAINE SEULE : le rejeu d'un échec (ou d'un plantage).
  if (const char* e = ::getenv("TERMOS_FUZZ_SEED")) {
    Alea r{std::strtoull(e, nullptr, 0)};
    g_graine = r.s;
    un_tirage(r.s, SIZE_MAX, r, vm, k, st);
    std::fprintf(stderr, "  [fuzz/regex] graine rejouée seule : %s\n", e);
    return;
  }

  Alea r{0xA0761D6478BD642FULL};
  const size_t n = iterations();
  for (size_t it = 0; it < n; ++it) {
    const uint64_t graine = r.s;   // UN ÉCHEC SE REJOUE DEPUIS SA SEULE GRAINE
    g_graine = graine;
    un_tirage(graine, it, r, vm, k, st);
  }

  // ⚠️ IMPRIMER : un fuzz dont presque tous les motifs sont refusés ne fuzze pas la machine.
  std::fprintf(stderr,
               "  [fuzz/regex] %zu tirages (%zu répétés) : %zu compilés, %zu refusés, %zu interrompus\n"
               "  [fuzz/regex] appariements : Trouve %zu, PasTrouve %zu, Interrompu %zu, BudgetEpuise %zu, "
               "PilePleine %zu\n"
               "  [fuzz/regex] oracle 2 : %zu tenus, %zu suspendus\n"
               "  [fuzz/regex] sondes coupées : %zu recherches sondées, %zu Interrompu ; %zu compilations Interrompue\n"
               "  [fuzz/regex] Vm : %zu (+%zu écartés) : index %zu, null %zu, SyntaxError %zu, TypeError %zu, "
               "Error %zu ; %zu croisés avec la feuille\n",
               k.tirages, k.repetes, k.compiles, k.refuses, k.interrompus_compil,
               k.issues[static_cast<size_t>(RegexIssue::Trouve)], k.issues[static_cast<size_t>(RegexIssue::PasTrouve)],
               k.issues[static_cast<size_t>(RegexIssue::Interrompu)],
               k.issues[static_cast<size_t>(RegexIssue::BudgetEpuise)],
               k.issues[static_cast<size_t>(RegexIssue::PilePleine)], k.oracle2_tenus, k.oracle2_suspendus,
               k.sondes, k.recherches_coupees, k.compil_coupees, k.vm,
               k.vm_ecartes, k.vm_valeur, k.vm_null, k.vm_syntax, k.vm_type, k.vm_error, k.vm_croises);
  // Ce que le fuzz ATTEINT, pour l'O6 de la tâche 16 : les instructions de la
  // machine et les natifs de RegExp.
  static const char* const kOps[] = {"Char", "CharCI", "Any", "Class", "Bol", "Eol", "WordB", "NotWordB",
                                     "Backref", "Split", "Jump", "Save", "RepeatInit", "RepeatStart",
                                     "RepeatEnter", "RepeatEnd", "RepeatChar", "LookStart", "LookEnd", "Match"};
  static_assert(std::size(kOps) == kRxOpCount);
  std::string ops;
  for (size_t i = 0; i < kRxOpCount; ++i) ops += std::string(" ") + kOps[i] + "=" + std::to_string(st.ops[i]);
  std::fprintf(stderr, "  [fuzz/regex] instructions :%s\n", ops.c_str());
  static const std::pair<NativeId, const char*> kNatifs[] = {
      {NativeId::RegExpProtoToString, "RegExp.prototype.toString"}, {NativeId::IntrIsRegExp, "%IsRegExp"},
      {NativeId::IntrIsConstructCall, "%IsConstructCall"}, {NativeId::IntrInstallRegExp, "%InstallRegExp"},
      {NativeId::IntrRegexCreate, "%RegexCreate"}, {NativeId::IntrRegexExecRaw, "%RegexExecRaw"},
      {NativeId::IntrRegexSearch, "%RegexSearch"}, {NativeId::IntrSetLastIndex, "%SetLastIndex"}};
  std::string nat;
  for (const auto& [id, nom] : kNatifs)
    nat += std::string(" ") + nom + "=" + std::to_string(vm.native_counts_for_tests()[static_cast<size_t>(id)]);
  std::fprintf(stderr, "  [fuzz/regex] natifs :%s\n", nat.c_str());

  // LE FUZZ FUZZE : la machine a trouvé ET échoué, l'oracle 2 a tenu, la Vm a tourné.
  CHECK(k.compiles > k.tirages / 10);
  CHECK(k.issues[static_cast<size_t>(RegexIssue::Trouve)] > 0);
  CHECK(k.issues[static_cast<size_t>(RegexIssue::PasTrouve)] > 0);
  CHECK(k.oracle2_tenus > 0);
  CHECK(k.vm_croises > 0);
  // LES ARRÊTS SONT ATTEINTS : sans eux, la pureté sur Interrompu (§11.5) est morte.
  CHECK(k.recherches_coupees > 0);
  CHECK(k.compil_coupees > 0);
}
