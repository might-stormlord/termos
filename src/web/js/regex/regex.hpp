// src/web/js/regex/regex.hpp -- LE SECOND MOTEUR (§11 de la spec du J3) : le
// compilateur de motifs (R1) et la machine de retour arrière (R2), la casse (R3).
//
// ⚠️ FEUILLE (§25.1) : n'inclut que la bibliothèque standard,
// web/engine/interrupt.hpp, web/js/bornes.hpp, web/js/number.hpp (est_blanc :
// UNE définition des blancs, celle de trim et de ToNumber) et web/js/casse.hpp
// (canonicaliser, R3). NI valeurs, NI tas, NI compilateur, NI machine : un motif
// et un sujet sont des std::u16string_view, une capture est une paire
// d'indices. La règle est MÉCANIQUE : couches.py (_regex_interdit, EN_TETES) et
// hermeticite.py (module web/js/regex), posées par la tâche R1.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

// Les drapeaux d'ES5.1 (§15.10.4.1) -- et AUCUN autre : `u`, `y`, `s` sont des
// SyntaxError nommées (§11.2).
enum RegexFlag : uint8_t { kRegexGlobal = 1, kRegexIgnoreCase = 2, kRegexMultiline = 4 };

// LE JEU D'INSTRUCTIONS (§11.3, affiné par le plan du satellite : les quatre
// instructions de répétition partagent UN descripteur RxQuant -- min, max,
// gourmandise et test du vide de RepeatMatcher dépendent les uns des autres).
// ⚠️ LISTE CLOSE : le switch de la machine est exhaustif (-Wswitch -Werror), et
// le cas web_js_regex_every_instruction_is_reached dit si chacune est ATTEINTE.
enum class RxOp : uint8_t {
  Char,         // a = unité
  CharCI,       // a = Canonicalize(unité) (R3) ; compare Canonicalize(sujet[e])
  Any,          // `.` : tout sauf LineTerminator (le drapeau i n'y change rien)
  Class,        // a = indice dans classes ; b = 1 si inversée ([^…])
  Bol,          // ^ (Multiline : drapeaux du programme)
  Eol,          // $
  WordB,        // \b
  NotWordB,     // \B
  Backref,      // a = n, 1 <= n <= captures
  Split,        // essaie pc + 1, POUSSE pc + b
  Jump,         // pc + b
  Save,         // a = case (2n : début, 2n+1 : fin)
  RepeatInit,   // a = quantificateur : compteur <- 0
  RepeatStart,  // a ; b = vers la sortie. Décide : sortir, entrer, ou les deux dans l'ordre de gourmandise
  RepeatEnter,  // a : position de l'itération <- pos ; captures de l'atome remises à undefined
  RepeatEnd,    // a ; b = vers le RepeatStart (négatif) : test du vide, compteur + 1, boucle
  RepeatChar,   // a : course sur l'atome À UN CARACTÈRE qui suit (Char/CharCI/Any/Class) ; sortie pc + 2
  LookStart,    // a = 1 : (?=…), 0 : (?!…) ; b = vers ce qui suit le LookEnd
  LookEnd,
  Match,
  kCount
};
inline constexpr size_t kRxOpCount = static_cast<size_t>(RxOp::kCount);

// ⚠️ LES SAUTS SONT RELATIFS (b, signé) : un quantificateur n'est connu
// qu'APRÈS son atome, et le compilateur INSÈRE son préfixe devant l'atome déjà
// émis -- des cibles absolues seraient toutes à reloger, des relatives ne
// bougent pas (l'atome se décale d'un bloc, ses cibles avec lui).
struct RxInstr {
  RxOp op = RxOp::Match;
  uint32_t a = 0;
  int32_t b = 0;
};

inline constexpr uint32_t kRxInfini = 0xFFFFFFFFu;   // max d'un `*`, `+`, `{n,}`

// UN QUANTIFICATEUR (ES5.1 §15.10.2.5, RepeatMatcher). Les registres sont des
// indices dans les registres de la machine ; les cases [cap_debut, cap_fin) sont
// celles des parenthèses capturantes de l'ATOME (parenIndex, parenCount).
struct RxQuant {
  uint32_t min = 0;
  uint32_t max = kRxInfini;
  bool gourmand = true;
  uint32_t compteur = 0;     // registre : itérations faites
  uint32_t position = 0;     // registre : position au début de l'itération en cours
  uint32_t cap_debut = 0;
  uint32_t cap_fin = 0;
};

struct RxPlage { char16_t debut; char16_t fin; };   // bornes comprises
// plages[premiere, premiere + n) : TRIÉES, DISJOINTES, FUSIONNÉES (une classe
// est un ENSEMBLE : l'ordre de ses membres n'a aucun effet -- D.2 m20).
struct RxClasse { uint32_t premiere = 0; uint32_t n = 0; };

// LE PROGRAMME COMPILÉ. Une valeur C++ PURE, sans cellule : la cellule Regex
// (R4) le possède ou l'emprunte au Chunk d'un littéral, et le tas le CHARGE à
// octets(). Immuable après regex_compile().
struct RegexProgram {
  std::vector<RxInstr> code;
  std::vector<RxQuant> quants;
  std::vector<RxPlage> plages;
  std::vector<RxClasse> classes;
  // S de §15.10.4.1 : le motif, `/` et fins de ligne ÉCHAPPÉS, "(?:)" pour le
  // vide -- la valeur de la propriété `source` (R4).
  std::u16string source;
  uint32_t captures = 0;     // NcapturingParens (§15.10.2.1)
  uint32_t registres = 0;
  uint8_t drapeaux = 0;      // RegexFlag
  [[nodiscard]] size_t octets() const;
};

enum class RegexCompil : uint8_t { Ok, Syntaxe, Interrompue };

// regex_compile a ses appelants de production : le compilateur de scripts (les
// littéraux `/…/`) et le constructeur de la Vm (RegExp.prototype), satellite R4a.
// ⚠️ ORPHELINE DÉCLARÉE (regex_search) : son appelant de production est
// l'intrinsèque %RegexExecRaw (R4b) ; retirer cette mention à son arrivée.
// D'ici là, seuls les tests.

// COMPILE `motif` avec `drapeaux` (ES5.1 §15.10.1, §15.10.4.1). Syntaxe : `erreur`
// porte le message NOMMÉ (il devient le message d'une SyntaxError). ⚠️ DANS CET
// ORDRE : la taille (kMaxPatternBytes) AVANT toute analyse ; les drapeaux ; puis
// l'analyse, dont la profondeur de groupes est bornée par kMaxNestingDepth
// (la descente récursive est bornée À L'ENTRÉE, jamais par la pile C++).
// `in.poll()` à chaque unité lue (§15.1, boucle n° 4) : Interrompue n'a rien écrit
// d'utile dans `out` (la compilation n'est pas reprenable, elle se REJOUE).
[[nodiscard]] RegexCompil regex_compile(std::u16string_view motif, std::u16string_view drapeaux,
                                        Interrupt& in, RegexProgram& out, std::u16string& erreur);

enum class RegexIssue : uint8_t { Trouve, PasTrouve, Interrompu, BudgetEpuise, PilePleine };

// La couverture des instructions (l'O6 du satellite) : nullptr en production.
struct RegexStats {
  std::array<uint64_t, kRxOpCount> ops{};
  uint64_t pas = 0;
  size_t pile_max = 0;
};

// LA RECHERCHE : la PREMIÈRE position i de [depuis, jusqu_a] (bornes COMPRISES,
// jusqu_a <= sujet.size()) où [[Match]](sujet, i) réussit -- la boucle des
// étapes 9-10 de §15.10.6.2 (exec), de SplitMatch (§15.5.4.14, avec jusqu_a = i
// pour un essai ancré) et de search (§15.5.4.12). Trouve : `captures` reçoit
// 2 * (captures + 1) entrées (-1 = undefined), [0] = i, [1] = endIndex.
// ⚠️ UNE FONCTION PURE de (programme, sujet, bornes) : elle n'écrit NULLE PART
// ailleurs que dans `captures`, et seulement sur Trouve. C'est ce qui rend
// l'abandon-et-rejeu SÛR (§11.5) : Interrompu se rejoue depuis le début.
// `budget` : kMaxBacktrackSteps en production, PARTAGÉ par toutes les positions
// essayées (un appel = un appariement, §11.4). BudgetEpuise et PilePleine sont
// des refus NOMMÉS chez l'appelant (§20.1 n° 2), jamais un « pas trouvé ».
[[nodiscard]] RegexIssue regex_search(const RegexProgram& p, std::u16string_view sujet, size_t depuis,
                                      size_t jusqu_a, Interrupt& in, uint64_t budget,
                                      std::vector<int32_t>& captures, RegexStats* stats = nullptr);

// Une instruction par ligne : « Nom », « Nom a » ou « Nom a b » ; une classe
// s'écrit « Class [a-c,x] » ou « Class ^[…] », un quantificateur
// « RepeatStart q0{1,inf} » / « {0,3}? ».
[[nodiscard]] std::string regex_disassemble_for_tests(const RegexProgram& p);

}  // namespace sshos::web::js
