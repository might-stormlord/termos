// src/web/js/vm.hpp -- LA MACHINE À PILE (§9 de la spec du J3) : trames,
// appels, coercition qui POUSSE une trame au lieu de récurser (§9.4), et UN
// SEUL point de sûreté, en tête de boucle (§9.2).
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"
#include "web/js/bornes.hpp"   // kMaxBacktrackSteps : regex_step_budget()
#include "web/js/chunk.hpp"
#include "web/js/frame.hpp"
#include "web/js/heap.hpp"
#include "web/js/native.hpp"
#include "web/js/opcode.hpp"   // Op : executer(Op) -- absent de l'en-tête du plan

namespace sshos::web::js {

struct NomConnu;   // noms_connus.hpp -- inclus par vm.cpp seul

// Retry : l'instruction a vu une allocation REFUSÉE avant tout effet visible
// (ni objet écrit, ni liaison, ni trame poussée ou dépilée, ni gestionnaire,
// ni pile sous ses opérandes) : la boucle la rembobine sur son premier octet,
// SANS remettre son étape à zéro, et le point de sûreté collecte avant de la
// réexécuter (§9.2, « collecter et rejouer sur refus »). Rendu par
// Vm::refus_du_tas() seul.
enum class Step : uint8_t { Next, Pushed, Returned, Threw, Interrupted, Aborted, Retry };

enum class AbortCause : uint8_t { None, Steps, Heap };

// CE QU'UN APPEL REND, ET CE QU'eval() REND. ⚠️ UN NATIF NE REND JAMAIS UN
// Step : Step est le vocabulaire de la BOUCLE, Completion celui d'un appel.
struct Completion {
  enum class Kind : uint8_t { Normal, Throw, Interrupted, Abort };
  Kind kind = Kind::Normal;
  Value value;                    // la valeur, ou l'exception si Throw
  AbortCause cause = AbortCause::None;
};

enum class ErrorKind : uint8_t { Error, TypeError, RangeError, SyntaxError, ReferenceError,
                                 EvalError, URIError, kCount };

// LES PROTOTYPES INTRINSÈQUES -- VIDES EN PHASE A, remplis par la phase B.
// Ils existent dès la phase A pour que la FORME des chaînes de prototypes
// soit juste : un objet littéral hérite d'Object.prototype dès la tâche 7.
struct Intrinsics {
  Obj* object_proto = nullptr;
  Obj* function_proto = nullptr;
  // ⚠️ UN Arr (ES5.1 §15.4.4 : « The Array prototype object is itself an
  // array ») -- vm.cpp le créait par new_object jusqu'à la phase B.
  Obj* array_proto = nullptr;
  Obj* string_proto = nullptr;     // Box(String, "")   -- ES5.1 §15.5.4
  Obj* number_proto = nullptr;     // Box(Number, +0)   -- ES5.1 §15.7.4
  Obj* boolean_proto = nullptr;    // Box(Boolean, false) -- ES5.1 §15.6.4
  // UNE Regex de motif vide : « The RegExp prototype object is itself a regular
  // expression object » (ES5.1 §15.10.6), propriétés « as if … new RegExp() ».
  Obj* regexp_proto = nullptr;   // TRACÉ
  // Box(Error, undefined) : « itself an Error object » (ES5.1 §15.11.4).
  std::array<Obj*, static_cast<size_t>(ErrorKind::kCount)> error_proto{};
  // L'`eval` INTRINSÈQUE (tâche 8), aussi posé sur le global. `CallEval` le
  // reconnaît PAR IDENTITÉ : appelé sous ce nom nu, c'est un eval DIRECT ;
  // appelé autrement (`var e = eval; e(s)`, ou par Call), un eval INDIRECT.
  Fun* eval = nullptr;
};

// ⚠️ ORPHELINE DÉCLARÉE (la classe entière : eval, resume, abandon, in_flight,
// global, intrinsics, heap, make_error) : son appelant de production est le
// pont des <script> (phase C), qui lira vm.global() pour y poser `document` ;
// retirer cette mention à son arrivée. D'ici là, seuls les tests l'appellent.
class Vm final : public RootSource {
 public:
  // ⚠️ NON MESURÉES (§16.1).
  static constexpr size_t kMaxStack = 64u * 1024u;               // cases
  static constexpr size_t kMaxSteps = 200u * 1000u * 1000u;      // par SCRIPT

  // Les deux créent le global et les intrinsèques, s'enregistrent comme
  // RootSource, puis exécutent l'AMORCE (§12.3).
  // SCELLE SA PROPRE AMORCE (commodité des tests : `Heap h; Vm vm(h);`) :
  // compile_bootstrap, c'est-à-dire l'IMAGE du processus (bootstrap.hpp, compilée
  // une fois) scellée dans CE tas. Une amorce qui ne compile pas, un tas qui n'a
  // pas la place du scellement, ou une amorce qui lève en s'exécutant : naufrage_
  // -- tout eval() avorte (un défaut de construction, jamais une rangée de page).
  explicit Vm(Heap& h);
  // INSTANCIE L'AMORCE PARTAGÉE : exécute `amorce` (un Chunk scellé par
  // compile_bootstrap ou seal_bootstrap SUR CE TAS) une fois, avec SA chaîne de portée -- le
  // bytecode est partageable, les fermetures ne le sont pas (§12.3).
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est bind::WindowHeap
  // (phase C) ; retirer cette mention à son arrivée. D'ici là, seuls les tests.
  // ⚠️ LE CONTRAT D'ENRACINEMENT DU CHUNK PARTAGÉ : une Vm vivante le tient
  // (amorce_, TRACÉ) -- et PERSONNE d'autre (l'IMAGE, hors du tas, ne tient
  // aucun Chunk : re-sceller en refait un). Entre compile_bootstrap() et la
  // première Vm, et chaque fois qu'aucune Vm vivante de ce tas ne le tient, il
  // n'est enraciné par rien : une collecte au repos le libère, et la Vm suivante
  // exécuterait un Chunk détruit. L'APPELANT qui garde l'amorce pour plusieurs
  // Vm (WindowHeap en phase C) l'ENRACINE lui-même, par sa propre RootSource,
  // pour toute la durée où il compte la réutiliser. Le Chunk doit venir de CE tas.
  Vm(Heap& h, Chunk* amorce);
  [[nodiscard]] bool compiled_its_own_bootstrap_for_tests() const { return amorce_propre_; }
  ~Vm() override;             // ⚠️ se DÉSINSCRIT du tas -- qui peut être celui d'une FENÊTRE
  Vm(const Vm&) = delete;
  Vm& operator=(const Vm&) = delete;

  // Compile et exécute un programme. Un script coupé par `in` rend
  // Kind::Interrupted et RESTE EN VOL : resume() le reprend à l'instruction
  // EXACTE, sans rien recompiler ni rejouer. Une erreur de compilation rend
  // Kind::Throw avec une SyntaxError (make_error). Un script encore en vol
  // quand eval() est rappelée est ABANDONNÉ d'abord.
  [[nodiscard]] Completion eval(std::u16string_view source, Interrupt& in);
  // Sans script en vol (une compilation interrompue n'est PAS reprenable,
  // §8), rend Kind::Normal et undefined.
  [[nodiscard]] Completion resume(Interrupt& in);
  [[nodiscard]] bool in_flight() const { return !trames_.empty(); }
  void abandon();                                    // vide trames et pile

  [[nodiscard]] Obj* global() const { return global_; }
  [[nodiscard]] const Intrinsics& intrinsics() const { return intr_; }
  [[nodiscard]] Heap& heap() const { return heap_; }

  // Une erreur JS NOMMÉE : une Box(Error) de prototype error_proto[k], avec
  // `message` propre. `name` vit sur le prototype (posé à la construction).
  // ⚠️ undefined AU PLAFOND DU TAS -- jamais une cellule nulle dans une Value ;
  // l'appelant interne en fait un Abort(Heap).
  [[nodiscard]] Value make_error(ErrorKind k, std::u16string_view message);

  // LE MESSAGE D'UNE EXCEPTION NON RATTRAPÉE, POUR LA RANGÉE DE DIAGNOSTIC
  // (§19.1 de la spec, D.2 m23). ⚠️ IL N'APPELLE JAMAIS DE JAVASCRIPT : il lit
  // `name` et `message` comme propriétés de DONNÉES (propres ou héritées) ; un
  // accesseur, ou une valeur qui n'est pas une chaîne, est remplacé par une
  // chaîne de repli. Appeler toString() ici serait la récursion C++ que la
  // décision 2 condamne, et un toString hostile pourrait boucler.
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le pont des
  // <script> (phase C), qui en fera la rangée d'un Threw ; retirer cette
  // mention à son arrivée.
  [[nodiscard]] std::u16string describe_exception(const Value& exc) const;

  void trace_roots(Tracer& t) override;

  [[nodiscard]] size_t safepoints_for_tests() const { return safepoints_; }
  // Le nombre d'instructions REMBOBINÉES pour collecter (Step::Retry).
  [[nodiscard]] size_t retries_for_tests() const { return rejeux_; }
  void set_max_steps_for_tests(size_t n) { max_steps_ = n; }
  // LE CROCHET DE L'ASSERT D'ÉPOQUE (Debug ; sans effet en Release) : le
  // prochain natif qui ÉCRIT sur un objet préexistant voit son retour Normal
  // changé en Retry -- l'assert de dispatch() doit tomber. Lu par
  // appeler_natif seul, sous #ifndef NDEBUG.
  void force_retry_after_a_native_write_for_tests() { rejeu_force_ = true; }
  // O6 (§23.4) : le nombre d'appels de chaque natif. Livrés ICI, lus par la tâche 16.
  [[nodiscard]] const std::array<uint32_t, kNativeCount>& native_counts_for_tests() const { return natifs_; }
  // O6 : le nombre de passages de chaque intrinsèque au répartiteur (Vm::appeler).
  [[nodiscard]] const std::array<uint32_t, kIntrinsicIdCount>& intrinsic_counts_for_tests() const { return intrinseques_; }

  // LES NOMS QUE LA MACHINE ET LES NATIFS ÉCRIVENT, internés une fois et TRACÉS
  // (la table d'internement est FAIBLE : non tracés, ils seraient purgés).
  // ⚠️ L'énumération est PUBLIQUE : un natif rend `atome(kLength)` au lieu
  // d'interner à chaque appel. Une tâche qui en ajoute un l'ajoute EN FIN, avant
  // kAtomes, avec sa chaîne dans le tableau local du constructeur.
  enum Atome : uint8_t { kLength, kPrototype, kConstructor, kMessage, kName, kValueOf,
                         kToString, kLineNumber, kUndefined, kNull, kTrue, kFalse, kObject,
                         kBoolean, kNumber, kString, kFunction, kArguments, kCallee, kEval,
                         // 12b : les champs d'un descripteur (ES5.1 §8.10.4), %GetOwnPropDesc.
                         kDescValue, kDescWritable, kDescEnumerable, kDescConfigurable, kDescGet, kDescSet,
                         // Satellite R4a : les propriétés d'une RegExp (ES5.1 §15.10.7) et
                         // celles du tableau d'exec (§15.10.6.2, R4b).
                         kLastIndex, kSource, kGlobal, kIgnoreCase, kMultiline, kIndex, kInput,
                         kAtomes };
  [[nodiscard]] Str* atome(Atome a) const { return atomes_[a]; }
  // ToObject pour un natif (Object(x), Object.prototype.valueOf) : la Box, ou
  // nullptr au plafond. PRÉCONDITION : une primitive ni null ni undefined.
  [[nodiscard]] Box* to_object_for_natives(const Value& primitive) { return envelopper(primitive); }
  // La liaison qu'un indice LIÉ d'un `arguments` désigne (liaison_liee), pour
  // le gel : la valeur à figer est celle de la liaison, pas celle, périmée, de
  // la propriété.
  [[nodiscard]] Property* liaison_liee_for_natives(Obj* o, const Str* cle) { return liaison_liee(o, cle); }
  // L'objet d'un Porteur (nullptr s'il n'existe pas encore : un `…Ctor` d'une
  // tâche ultérieure). Appelant : %Install (natives_intrinsics.cpp).
  [[nodiscard]] Obj* porteur_for_natives(Porteur p) const { return porteurs_[static_cast<size_t>(p)]; }
  // L'AIDE DE L'AMORCE pour `apply` (CreateListFromArrayLike, %ArrayLikeToDense) :
  // une fonction de l'amorce, TRACÉE, appelée par appeler() quand le chemin en
  // données d'`apply` rencontre un accesseur. Appelant : %RegisterHelper
  // (natives_intrinsics.cpp). nullptr tant que l'amorce ne l'a pas posée (une
  // amorce d'essai) : `apply` lève alors une TypeError nommée.
  void set_array_like_helper_for_natives(Fun* f) { aide_tableau_ = f; }
  // [[CanPut]] (ES5.1 §8.12.4), PUR -- pour %CanPut (12c) : l'amorce le teste
  // AVANT un `o[k] = v` qui, non strict, ignorerait un refus que la norme lève
  // (Throw = true dans les intégrées). Plus la règle de création des tableaux
  // (§15.4.5.1 étape 4.b : un indice >= length non inscriptible), atteinte
  // seulement quand l'écriture CRÉERAIT la propriété (§8.12.5 étape 6).
  [[nodiscard]] bool can_put_for_natives(Obj* o, const Str* cle);
  // [[Delete]] pour %DeleteOrThrow (12c) : le code de supprimer() (1, 0, -1, -2).
  [[nodiscard]] int delete_for_natives(Obj* o, Str* cle) { return supprimer(o, cle); }
  // %IsConstructCall (satellite R4b) : la trame COURANTE -- celle de la fonction
  // d'amorce qui exécute le CallIntrinsic -- a-t-elle été poussée par `new` ?
  // ES5.1 §15.10.3.1 (appel) et §15.10.4.1 (new) ne diffèrent que par là. Pure lecture.
  [[nodiscard]] bool current_call_constructs() const {
    return !trames_.empty() && trames_.back().retour == RetourVers::Construit;
  }
  // LE BUDGET DE PAS D'UN APPARIEMENT (§11.4) : kMaxBacktrackSteps en production.
  [[nodiscard]] uint64_t regex_step_budget() const { return budget_motifs_; }
  void set_regex_step_budget_for_tests(uint64_t n) { budget_motifs_ = n; }

 private:
  // POURQUOI UN APPEL N'A PAS PU POUSSER SA TRAME : les deux causes n'ont pas
  // la même suite (§19.1) -- la profondeur est une faute DU SCRIPT, qu'il
  // peut rattraper (RangeError) ; le tas plein avorte (Abort(Heap)).
  enum class Empile : uint8_t { Ok, Profondeur, Tas };
  // LES ÉTAPES D'UNE CONVERSION ToPrimitive (vm.cpp, to_primitive) : un
  // accesseur PUIS une méthode, pour chacun des deux essais, plus « rien ».
  static constexpr uint32_t kEtapesConversion = 5;

  [[nodiscard]] Step dispatch(Interrupt& in);
  [[nodiscard]] Step executer(Op op);                // le switch EXHAUSTIF
  // ⚠️ PRIVÉE : `grep -rn "push_frame" src/` -> vm.cpp SEUL (§9.5).
  [[nodiscard]] Empile push_frame(Fun* f, Value this_v, uint32_t argv, uint32_t argc,
                                  RetourVers retour, uint32_t dest);
  [[nodiscard]] Step op_return();                    // l'autre moitié du §9.4
  // Pose exception_ et rend Threw. Si l'erreur ne s'alloue pas : Retry ou
  // Abort(Heap), par refus_du_tas() -- lever() n'est appelé qu'AVANT tout
  // effet visible de l'instruction, sauf lever_apres_effet().
  [[nodiscard]] Step lever(ErrorKind k, std::u16string_view message);
  // Le même, quand l'instruction a DÉJÀ eu un effet visible : un tas refusé
  // y est un Abort(Heap) direct (remonter(), après sa première liaison).
  [[nodiscard]] Step lever_apres_effet(ErrorKind k, std::u16string_view message);
  [[nodiscard]] Value fabriquer_erreur(ErrorKind k, std::u16string_view message);   // undefined au plafond
  // L'EXCEPTION EN VOL (exception_) RATTRAPÉE par le gestionnaire le plus
  // récent : rend faux s'il n'y en a aucun (elle remonte à eval()).
  [[nodiscard]] bool rattraper();
  // ToPrimitive de la case `slot` (§9.4), avec indication de type : rend Next
  // quand la case contient une primitive, Pushed quand un valueOf/toString (ou
  // l'accesseur qui le porte) est en vol, Threw sur TypeError.
  [[nodiscard]] Step to_primitive(uint32_t slot, bool hint_string);

  // --- outillage de vm.cpp ---------------------------------------------------
  struct Trouve;
  [[nodiscard]] Completion conclure(Step st);
  void collecter_au_repos();                         // collect_when_idle(), HORS de dispatch()
  // LES DEUX ISSUES D'UNE ALLOCATION REFUSÉE (§9.2). ⚠️ LE CHOIX EST CELUI DE
  // L'APPELANT, et il se lit dans le code :
  //  - refus_du_tas() : AUCUN effet visible n'a encore eu lieu dans cette
  //    instruction -- Retry la première fois (le point de sûreté collecte,
  //    puis l'instruction se réexécute), Abort(Heap) si une collecte a DÉJÀ
  //    été faite pour elle (rejeu_) ou si rien ne la déclencherait ;
  //  - tas_epuise() : Abort(Heap) direct. Réservé aux sites qui ont DÉJÀ
  //    écrit quelque chose de visible -- un rejeu y REJOUERAIT un effet.
  //    `grep -n "tas_epuise()" src/web/js/vm.cpp` rend la liste des
  //    exceptions nommées au §9.2 (remonter() après sa première liaison,
  //    lever_apres_effet(), la forme inconnue d'appeler()), plus la
  //    définition et le second refus de refus_du_tas().
  [[nodiscard]] Step refus_du_tas();
  [[nodiscard]] Step tas_epuise();
  [[nodiscard]] Step echec_empile(Empile e);
  [[nodiscard]] Step echec_suppression(int s);   // -2 : RangeError ; -1 : Abort(Heap)
  [[nodiscard]] Step appel_interne(Value fn, Value this_v, uint32_t argv, uint32_t argc,
                                   uint32_t etape);
  [[nodiscard]] Fun* creer_fonction(Chunk* c, uint32_t g, Env* portee, Value this_v);
  // ToObject D'UNE PRIMITIVE (ES5.1 §9.9) -- jamais null/undefined (l'appelant
  // a levé avant). nullptr au plafond du tas. N'exécute jamais de JS.
  [[nodiscard]] Box* envelopper(const Value& primitive);
  // LA REMONTÉE D'UN CODE GLOBAL OU D'EVAL (ES5.1 §10.5) dans le maillon
  // `variables` (le global, ou le maillon variable de l'appelant d'un eval
  // direct) ; les fonctions ferment sur `portee`. `configurable` : vrai pour
  // le code d'eval (étape 2). Rend Next, Aborted (tas) ou Threw (TypeError de
  // l'étape 5.e).
  [[nodiscard]] Step remonter(Chunk* c, Env* variables, Env* portee, bool configurable);
  // LE MAILLON LEXICAL DU PROGRAMME (décision du contrôleur, tâche 8) : les
  // refus de redéclaration À L'ENTRÉE, avant toute instruction. `programme` :
  // aussi les let/const de tête du script ; sinon (un eval qui déclare dans
  // le global) seulement ses var et fonctions.
  [[nodiscard]] Step verifier_couche_lexicale(Chunk* c, bool programme);
  // TOUT APPEL D'UN Fun passe ici, `new` compris (Construit) : la forme Script
  // pousse sa trame ; la forme Intrinsic est reconnue par le répartiteur (§12.1) ;
  // la forme Native passe par appeler_natif (§9.5) ; `call`, `apply` et une Bound
  // se DÉPLIENT -- une boucle bornée (kMaxDepliage), jamais une récursion. Rend
  // Next (Pile, Construit), Pushed (Recu), Returned (Recu rendu sans trame :
  // l'eval d'une non-chaîne, un natif), ou l'échec.
  [[nodiscard]] Step appeler(Fun* f, Value this_v, uint32_t argv, uint32_t argc, RetourVers retour,
                             uint32_t dest);
  // ⚠️ NON MESURÉE (§16.1). Au-delà : RangeError « pile d'exécution épuisée ».
  // Une chaîne `apply` qui se contient elle-même ([A, a] avec a[1] = a) dépilerait
  // sans fin DANS une instruction.
  static constexpr uint32_t kMaxDepliage = 1024;
  // ⚠️ NON MESURÉE. Les arguments d'un `apply` au-delà : RangeError.
  // ⚠️ RECOPIÉE dans l'aide %ArrayLikeToDense de l'amorce (builtins_boot.cpp) : 16 384.
  static constexpr uint32_t kMaxArgumentsApply = kMaxStack / 4;
  static_assert(kMaxArgumentsApply == 16384, "recopier la borne dans l'aide d'apply de l'amorce");
  // L'ÉTAPE D'UN `apply` DONT L'AIDE DE L'AMORCE EST EN VOL (12b) : au retour, la
  // case du second argument reçoit le tableau dense rendu. Au-delà de toute étape
  // de conversion (5 par opérande, 256 opérandes au plus).
  static constexpr uint32_t kEtapeApply = 0xFFFFFF00u;
  // LE TREMPLIN : une trame à soi pour un appel dont les opérandes ne sont plus
  // des cases de l'instruction. Pousse [this, args] au-dessus de sp_, dans SA
  // trame (callee = f, chunk = tremplin_). Rend Pushed (Recu) ou Next.
  [[nodiscard]] Step pousser_tremplin(Fun* f, Value this_v, uint32_t argv, uint32_t argc,
                                      RetourVers retour, uint32_t dest);
  // `Function(p…, corps)` (ES5.1 §15.3.2.1), appelé ou construit : chaque
  // argument en ToString -- EN PLACE si `en_place`, sans JS sinon (appeler() a
  // pris le tremplin s'il en fallait) --, compile_function, et une fermeture sur
  // la portée GLOBALE.
  [[nodiscard]] Step construire_fonction(uint32_t argv, uint32_t argc, bool en_place,
                                         RetourVers retour, uint32_t dest);
  // VRAI si appeler `f` (un natif, ou l'intrinsèque Function) exigerait du JS :
  // un ToString/ToNumber sur un receveur (sauf `construit`) ou un argument qui
  // est un OBJET. Pur.
  [[nodiscard]] bool exige_js_pour(const Fun* f, bool construit, const Value& recv, uint32_t argv,
                                   uint32_t argc) const;
  // LE CHEMIN EN DONNÉES DE `apply` (ES5.1 §15.3.4.3 étapes 5-7) : `length` puis
  // chaque indice de `o`, lus SANS JS, écrits dans [vers, vers + n). ExigeJs : un
  // accesseur trouvé, ou un `length` objet ; TropLong : ToUint32(length) > max ;
  // Tas : la clé d'un indice (ou l'unité d'une Box String) ne s'alloue pas.
  enum class Lecture : uint8_t { Ok, ExigeJs, TropLong, Tas };
  [[nodiscard]] Lecture lire_tableau_en_donnees(Obj* o, uint32_t vers, uint32_t max, uint32_t& n);
  // [[Construct]] d'une fonction de SCRIPT (ES5.1 §13.2.2) : l'objet neuf, de
  // prototype F.prototype (ou Object.prototype), puis la trame.
  [[nodiscard]] Step construire_script(Fun* f, uint32_t argv, uint32_t argc, uint32_t dest);
  // L'APPEL D'UN NATIF (§9.5), voir vm.cpp.
  // `operandes_en_place` : le receveur (s'il est une case) et les arguments sont des
  // CASES DE L'INSTRUCTION -- vrai pour `Call`, `New`, `Tremplin` (et pour
  // `CallIntrinsic`, 12a : receveur hors pile MAIS arguments en place) ; faux pour
  // un appel interne (Recu) et pour un appel déplié (bind, apply) -- qui n'arrivent
  // ici que si aucune conversion n'exige de JS (sinon : le tremplin). ⚠️ `this_slot == kHorsPile` ne dit
  // PAS « hors place » : c'est pourquoi le paramètre est explicite.
  [[nodiscard]] Step appeler_natif(Fun* f, Value this_v, uint32_t this_slot, uint32_t argv,
                                   uint32_t argc, bool operandes_en_place, RetourVers retour,
                                   uint32_t dest);
  // Convertit l'opérande `k` (0 = receveur, 1 + i = argument i) logé dans la case
  // `slot` selon `c` -- EN PLACE, reprenable (étapes [5k, 5k+4], §9.4).
  [[nodiscard]] Step convertir_operande(uint32_t k, uint32_t slot, Coerce c, bool receveur);
  // La même table pour une PRIMITIVE seulement (un appel hors place : aucun JS
  // n'y peut tourner), sans étape. Rend Next, Threw ou Retry.
  [[nodiscard]] Step convertir_sans_js(Value& v, Coerce c, bool receveur);
  [[nodiscard]] bool installer_natifs();             // le constructeur ; faux au plafond
  // Le corps commun des deux constructeurs, AVANT l'amorce : atomes, prototypes,
  // global, natifs, intrinsèques, tremplin. Pose naufrage_ au plafond.
  void construire();
  // Exécute le programme d'amorce (§12.3) sous une Interrupt locale sans source :
  // la machine tourne DANS le constructeur. Faux : naufrage_.
  [[nodiscard]] bool executer_amorce(Chunk* c);
  // LE PROGRAMME COMPILÉ `c`, de la remontée à la fin : les refus de
  // redéclaration, la remontée (rejouée une fois après collecte), la trame Fin
  // et dispatch(). Appelants : eval() et executer_amorce().
  [[nodiscard]] Completion lancer_programme(Chunk* c, Interrupt& in);
  // LE REFUS NOMMÉ (§5.2, §12.2) -- LA SEULE à lire la table de noms_connus.hpp.
  // La ligne du même nom dont le porteur correspond au receveur : (prototype) la
  // chaîne du receveur -- celle de sa primitive pour une primitive -- contient
  // porteurs_[p] ; (constructeur, Math…) le receveur EST porteurs_[p] ; (Global)
  // le receveur est undefined. nullptr sinon.
  [[nodiscard]] const NomConnu* nom_connu(const Value& receveur, const Str* nom) const;
  // Le message du TypeError d'un appel dont l'appelé `fn` n'est pas une fonction :
  // nommé par la table latérale (`nom`, nullptr si l'appel n'est pas `o.nom(…)`).
  [[nodiscard]] std::u16string message_non_fonction(const Value& fn, const Value& receveur,
                                                    const Str* nom) const;
  static constexpr uint32_t kHorsPile = 0xFFFFFFFFu; // un receveur qui n'est pas une case
  // L'EVAL (§20.2) : `direct` -- le maillon, le maillon variable et le `this`
  // de l'appelant ; sinon le global. Compile, pose les déclarations, pousse
  // la trame (rendue par End).
  [[nodiscard]] Step entrer_eval(uint32_t argv, uint32_t argc, bool direct, RetourVers retour,
                                 uint32_t dest);
  [[nodiscard]] Step rendre(Value v);                // le retour d'une trame : Return, et End d'un eval
  [[nodiscard]] Args* creer_arguments(Fun* f, Env* env, uint32_t argv, uint32_t argc);
  // La liaison qu'un indice LIÉ d'un `arguments` désigne, ou nullptr.
  [[nodiscard]] Property* liaison_liee(Obj* o, const Str* cle);
  [[nodiscard]] Trouve trouver(Obj* o, const Str* cle, bool chaine);
  [[nodiscard]] Step lire(const Value& base, Str* cle, uint32_t etape_appel, Value& out);
  [[nodiscard]] Step ecrire(Obj* o, Str* cle, uint32_t slot_v, const Value& receveur,
                            uint32_t etape_appel);
  // PutValue SUR UNE PRIMITIVE (ES5.1 §8.7.2, non strict) : une propriété PROPRE
  // (indice, `length` d'une chaîne) bloque ; un mutateur HÉRITÉ est appelé avec la
  // primitive pour `this` ; tout le reste est ignoré. Rend Next ou Pushed.
  [[nodiscard]] Step ecrire_sur_primitive(const Value& base, Str* cle, uint32_t slot_v, uint32_t etape_appel);
  [[nodiscard]] int supprimer(Obj* o, Str* cle);
  [[nodiscard]] Step op_nom(Op op, Str* nom);
  [[nodiscard]] Step op_set_name(Str* nom);
  [[nodiscard]] Step op_elem(Op op);
  [[nodiscard]] Step op_binaire(Op op);
  [[nodiscard]] Step op_egal(bool negation);
  [[nodiscard]] Step op_appel(Op op, uint32_t argc);
  [[nodiscard]] Step op_for_in_prepare();
  [[nodiscard]] Step op_for_in_next(uint32_t sortie);
  [[nodiscard]] Str* en_chaine(const Value& primitive);   // nullptr = plafond du tas
  [[nodiscard]] Value typeof_de(const Value& v);
  [[nodiscard]] Value objet(Obj* o) const;               // Value::object ou Value::function

  Heap& heap_;
  Obj* global_ = nullptr;
  Env* env_global_ = nullptr;
  // LE MAILLON LEXICAL DU PROGRAMME : déclaratif, parent env_global_, PARTAGÉ
  // d'un eval() au suivant -- les let/const de tête d'un script y vivent, pas
  // sur l'objet global (le comportement des navigateurs ; la spec se tait).
  Env* env_lexical_ = nullptr;
  // L'Interrupt du dispatch en cours : un eval COMPILE au milieu d'une
  // instruction, et la compilation se consulte comme le reste (§15.1).
  // Posé à l'entrée de dispatch(), remis à nullptr à CHACUNE de ses sorties.
  Interrupt* interruption_ = nullptr;
  Intrinsics intr_;
  // ⚠️ TAILLE FIXE, JAMAIS UN std::vector (§9.1) : les natifs recevront des
  // `const Value* argv` POINTANT DANS CETTE PILE, et un push_back qui réalloue
  // les ferait pendre.
  std::unique_ptr<Value[]> pile_;
  uint32_t sp_ = 0;
  std::vector<Frame> trames_;
  Value exception_;
  // UN `try` OUVERT (TryBegin) : où reprendre quand une exception tombe.
  // Empilés par TryBegin, dépilés par TryEnd, par l'exception qu'ils
  // rattrapent, et EN BLOC avec leur trame quand elle rend (un `return` qui
  // sort d'un try sans finally n'émet aucun TryEnd : Frame::base_gestionnaires).
  struct Gestionnaire {
    uint32_t trame;      // indice dans trames_
    uint32_t sp;         // pile à restaurer
    uint32_t cible;      // pc du catch
    Env* env;            // maillon à restaurer -- TRACÉ
  };
  std::vector<Gestionnaire> gestionnaires_;
  size_t steps_ = 0, max_steps_ = kMaxSteps, safepoints_ = 0;
  Chunk* programme_ = nullptr;     // le Chunk en cours, enraciné

  std::array<Str*, kAtomes> atomes_{};   // l'énumération Atome, partie publique
  Value resultat_;                 // la complétion d'un programme fini, entre End et eval()
  AbortCause cause_ = AbortCause::None;
  uint32_t ip_ = 0;                // le premier octet de l'instruction en cours (lignes d'erreur)
  // L'INSTRUCTION EN COURS A DÉJÀ ÉTÉ REMBOBINÉE POUR UNE COLLECTE (Retry) :
  // un second refus est un vrai Abort(Heap). Posé par refus_du_tas(), effacé
  // par dispatch() dès qu'une instruction rend autre chose que Retry, par
  // eval() et par abandon(). ⚠️ PAS effacé par un Interrupted : la collecte
  // a eu lieu AVANT le test d'arrêt, resume() réexécute après elle.
  bool rejeu_ = false;
  size_t rejeux_ = 0;              // retries_for_tests()
  bool naufrage_ = false;          // le constructeur a manqué de tas : tout eval() avorte
  std::array<uint32_t, kNativeCount> natifs_{};      // O6
  std::array<uint32_t, kIntrinsicIdCount> intrinseques_{};   // O6
  Chunk* tremplin_ = nullptr;      // [Tremplin][Return] -- TRACÉ
  bool rejeu_force_ = false;       // force_retry_after_a_native_write_for_tests()
  // OÙ L'INSTALLATEUR POSE (Porteur -> objet) : TRACÉS. Remplis par le
  // constructeur AVANT installer_natifs() pour les objets qui existent déjà,
  // par l'installateur lui-même pour les `…Ctor` (champ `definit`).
  std::array<Obj*, kPorteurCount> porteurs_{};
  // UNE Fun PAR INTRINSÈQUE DE L'AMORCE (porteur Intrinseque), indexée par
  // NativeId, posée sur AUCUN objet -- appelée par Op::CallIntrinsic. TRACÉES.
  std::array<Fun*, kNativeCount> intrinseques_amorce_{};
  Chunk* amorce_ = nullptr;         // TRACÉ : tenu jusqu'à ce que les fermetures le tiennent, et après
  Fun* aide_tableau_ = nullptr;     // TRACÉ : %ArrayLikeToDense (set_array_like_helper_for_natives)
  bool amorce_propre_ = false;
  uint64_t budget_motifs_ = kMaxBacktrackSteps;   // regex_step_budget()
};

}  // namespace sshos::web::js
