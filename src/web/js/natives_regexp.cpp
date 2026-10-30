// src/web/js/natives_regexp.cpp -- LES NATIFS DE RegExp (satellite R4b ; ES5.1
// §15.10.4-.6), et les deux intrinsèques des formes à motif de String (R5,
// §15.5.4.10-.12, .14 ; leurs habillages dans l'amorce). Le constructeur, exec et test sont des HABILLAGES de l'amorce
// (builtins_boot.cpp) : §15.10.6.2 convertit `string` (étape 2) PUIS lit
// lastIndex (étape 5), qui peut exécuter du JavaScript -- ici n'arrive que ce qui
// est déjà converti. %InstallRegExp vit dans natives_intrinsics.cpp, à côté de
// %InstallCtor dont il partage les aides de pose.
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) ; il ne lit que des propriétés
// de DONNÉES non configurables (lastIndex, §12.9) ou le programme lui-même.
// ⚠️ ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) : la seule écriture sur un objet
// préexistant est lastIndex, À LA FIN (§11.5) -- et par %SetLastIndex (R5), qui
// n'alloue rien.
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "web/js/native.hpp"
#include "web/js/regexp.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

Completion interrompu() { return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None}; }

bool est_regex(const Value& v) { return v.is_object() && v.as_obj()->cell_kind() == CellKind::Regex; }

}  // namespace

// RegExp.prototype.toString (ES5.1 §15.10.6.4) : "/" + source + "/" puis g, i, m
// dans cet ordre -- lus sur le PROGRAMME : source, global, ignoreCase et multiline
// sont non inscriptibles et non configurables (§15.10.7), c'est la même valeur.
// Le receveur est contrôlé par le répartiteur (Verif::RegExp).
Completion nat_regexp_proto_to_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  const RegexProgram& p = static_cast<const Regex*>(self.as_obj())->program();
  std::u16string r = u"/" + p.source + u"/";
  if (p.drapeaux & kRegexGlobal) r += u'g';
  if (p.drapeaux & kRegexIgnoreCase) r += u'i';
  if (p.drapeaux & kRegexMultiline) r += u'm';
  Str* s = vm.heap().new_string(r);
  if (s == nullptr) return native_heap_refusal();
  return native_value(Value::string(s));
}

// %IsRegExp(x) : [[Class]] "RegExp", c'est-à-dire une cellule Regex. Aucune
// propriété lue (ES5.1 §15.10.4.1 : « If pattern is an object R whose [[Class]] … »).
Completion intr_is_regexp(Vm&, const Value&, const Value* argv, size_t argc, Interrupt&) {
  return native_value(Value::boolean(argc > 0 && est_regex(argv[0])));
}

// %IsConstructCall() : la fonction d'amorce qui l'appelle a-t-elle été appelée
// par `new` ? (§15.10.3.1 contre §15.10.4.1.)
Completion intr_is_construct_call(Vm& vm, const Value&, const Value*, size_t, Interrupt&) {
  return native_value(Value::boolean(vm.current_call_constructs()));
}

// %RegexCreate(P, F) (ES5.1 §15.10.4.1, étapes après la conversion) : P et F sont
// DÉJÀ des chaînes (l'habillage a fait ToString, dans l'ordre). Le motif est
// compilé ICI, à l'exécution -- c'est le chemin du motif construit (§11.3) : les
// bornes de taille et de profondeur y refusent par leur nom.
Completion intr_regex_create(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc < 2 || !argv[0].is_string() || !argv[1].is_string())
    return native_throw(vm, ErrorKind::TypeError, u"%RegexCreate : usage interne");
  auto prog = std::make_unique<RegexProgram>();
  std::u16string erreur;
  switch (regex_compile(argv[0].as_str()->view(), argv[1].as_str()->view(), in, *prog, erreur)) {
    case RegexCompil::Ok: break;
    case RegexCompil::Interrompue: return interrompu();   // rien d'écrit : CallIntrinsic se rejoue
    case RegexCompil::Syntaxe:
      return native_throw(vm, ErrorKind::SyntaxError, u"expression régulière invalide : " + erreur);
  }
  // Le programme est POSSÉDÉ par la cellule (chargé par new_regex) ; nullptr au
  // plafond : rien d'observable n'a eu lieu, le répartiteur rejoue.
  Regex* r = regexp_instancier(vm, vm.intrinsics().regexp_proto, std::move(prog), nullptr, 0);
  if (r == nullptr) return native_heap_refusal();
  return native_value(Value::object(r));
}

// %RegexExecRaw(R, S, i, mode) -- ES5.1 §15.10.6.2, étapes 6 à 15 ; mode 0 : exec
// (le tableau), 1 : test (le booléen). R est une RegExp, S une chaîne, i un nombre
// DÉJÀ entier (l'habillage a fait ToString et ToInteger, dans l'ordre de la norme).
// ⚠️ L'ORDRE EST LA SÛRETÉ (§11.5) : (1) apparier -- pur, rejouable ; (2) TOUTES les
// allocations ; (3) SEULE écriture sur un objet préexistant : lastIndex, À LA FIN.
// Un Interrupted rendu en (1) n'a RIEN écrit : CallIntrinsic se rejoue en entier.
Completion intr_regex_exec_raw(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc < 4 || !est_regex(argv[0]) || !argv[1].is_string() || !argv[2].is_number())
    return native_throw(vm, ErrorKind::TypeError, u"%RegexExecRaw : usage interne");
  Regex* R = static_cast<Regex*>(argv[0].as_obj());
  const Str* S = argv[1].as_str();
  const RegexProgram& p = R->program();
  const bool global = (p.drapeaux & kRegexGlobal) != 0;
  const bool test = argv[3].is_number() && argv[3].as_number() == 1;
  const double i = global ? argv[2].as_number() : 0;                  // étapes 6-7
  const double longueur = static_cast<double>(S->length());
  // lastIndex est TOUJOURS une propriété propre de données (non configurable :
  // jamais supprimée, jamais changée en accesseur -- §12.9).
  Property* li = R->find_own(vm.atome(Vm::kLastIndex));
  if (li == nullptr || (li->flags & kAccessor))
    return native_throw(vm, ErrorKind::TypeError, u"%RegexExecRaw : lastIndex absent");
  // [[Put]](…, true) (étapes 9.a et 11) : non inscriptible -> TypeError (Object.freeze, ou
  // defineProperty {writable: false}, que §8.12.9 permet sur une non-configurable).
  auto peut_ecrire = [&] { return (li->flags & kWritable) != 0; };
  const Value rien = test ? Value::boolean(false) : Value::null();
  if (i < 0 || i > longueur) {                                         // étape 9.a
    if (!peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
    R->set_own_value(li, Value::number(0));
    return native_value(rien);
  }
  std::vector<int32_t> caps;
  switch (regex_search(p, S->view(), static_cast<size_t>(i), S->length(), in, vm.regex_step_budget(), caps)) {
    case RegexIssue::Interrompu:
      return interrompu();                     // RIEN n'a été écrit (Global Constraints)
    case RegexIssue::BudgetEpuise:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : budget de retour arrière épuisé");
    case RegexIssue::PilePleine:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : pile de retour arrière pleine");
    case RegexIssue::PasTrouve:                                        // étape 9.a, MÊME sans g (ES5.1)
      if (!peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
      R->set_own_value(li, Value::number(0));
      return native_value(rien);
    case RegexIssue::Trouve: break;
  }
  if (global && !peut_ecrire()) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
  Value resultat = Value::boolean(true);
  if (!test) {
    // 2. ALLOUER : le tableau (prototype Array.prototype), une Str par capture
    //    définie, `index` et `input` (étapes 13-15). Tout sur des cellules NEUVES.
    Heap& h = vm.heap();
    Arr* A = h.new_array(vm.intrinsics().array_proto);
    if (A == nullptr || !A->reserve_own(h, 2)) return native_heap_refusal();
    for (size_t k = 0; k < caps.size(); k += 2) {
      Value v;
      if (caps[k] >= 0) {
        Str* s = h.new_string(S->view().substr(static_cast<size_t>(caps[k]), static_cast<size_t>(caps[k + 1] - caps[k])));
        if (s == nullptr) return native_heap_refusal();
        v = Value::string(s);
      }
      if (!A->put_index(h, static_cast<uint32_t>(k / 2), v)) return native_heap_refusal();
    }
    if (!A->add_own(h, vm.atome(Vm::kIndex), Value::number(caps[0]), kDefaultData) ||
        !A->add_own(h, vm.atome(Vm::kInput), argv[1], kDefaultData))
      return native_heap_refusal();
    resultat = Value::object(A);
  }
  // 3. LA SEULE ÉCRITURE SUR UN OBJET PRÉEXISTANT, LA DERNIÈRE (étape 11).
  if (global) R->set_own_value(li, Value::number(caps[1]));
  return native_value(resultat);
}

// %RegexSearch(R, S, q, fin) -- satellite R5 : la PREMIÈRE position de [q, fin]
// (bornes comprises) où [[Match]] réussit. C'est SplitMatch (ES5.1 §15.5.4.14, les
// « z is failure, q = q + 1 » de la norme sont les positions qu'elle essaie) et la
// recherche de search (§15.5.4.12). ⚠️ lastIndex n'est NI LU NI ÉCRIT, `global` est
// ignoré : les deux méthodes l'exigent. Rend null, ou un tableau NEUF
// [début, fin, cap1, …, capN] (capture : chaîne ou undefined). Aucun objet
// préexistant n'est écrit : un Interrupted ou un refus du tas se rejoue en entier.
Completion intr_regex_search(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  if (argc < 4 || !est_regex(argv[0]) || !argv[1].is_string() || !argv[2].is_number() || !argv[3].is_number())
    return native_throw(vm, ErrorKind::TypeError, u"%RegexSearch : usage interne");
  const Str* S = argv[1].as_str();
  const double q = argv[2].as_number(), fin = argv[3].as_number();
  if (!(q >= 0) || q != static_cast<double>(static_cast<size_t>(q)) || !(fin >= q) ||
      fin != static_cast<double>(static_cast<size_t>(fin)) || fin > static_cast<double>(S->length()))
    return native_throw(vm, ErrorKind::TypeError, u"%RegexSearch : bornes hors de la chaîne");
  const RegexProgram& p = static_cast<Regex*>(argv[0].as_obj())->program();
  std::vector<int32_t> caps;
  switch (regex_search(p, S->view(), static_cast<size_t>(q), static_cast<size_t>(fin), in, vm.regex_step_budget(),
                       caps)) {
    case RegexIssue::Interrompu:
      return interrompu();                     // RIEN n'a été écrit (Global Constraints)
    case RegexIssue::BudgetEpuise:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : budget de retour arrière épuisé");
    case RegexIssue::PilePleine:
      return native_throw(vm, ErrorKind::Error, u"expression régulière : pile de retour arrière pleine");
    case RegexIssue::PasTrouve:
      return native_value(Value::null());
    case RegexIssue::Trouve: break;
  }
  Heap& h = vm.heap();
  Arr* A = h.new_array(vm.intrinsics().array_proto);
  if (A == nullptr || !A->put_index(h, 0, Value::number(caps[0])) || !A->put_index(h, 1, Value::number(caps[1])))
    return native_heap_refusal();
  for (size_t k = 2; k < caps.size(); k += 2) {
    Value v;
    if (caps[k] >= 0) {
      Str* s = h.new_string(S->view().substr(static_cast<size_t>(caps[k]), static_cast<size_t>(caps[k + 1] - caps[k])));
      if (s == nullptr) return native_heap_refusal();
      v = Value::string(s);
    }
    if (!A->put_index(h, static_cast<uint32_t>(k / 2 + 1), v)) return native_heap_refusal();
  }
  return native_value(Value::object(A));
}

// %SetLastIndex(R, v) -- satellite R5 : [[Put]](R, "lastIndex", v, true), pour la
// boucle globale de match et de replace (ES5.1 §15.5.4.10 étapes 8.a et 8.f.ii).
// lastIndex est une propriété propre de DONNÉES non configurable (§15.10.7.5) :
// l'écrire n'exécute aucun JavaScript ; non inscriptible -> TypeError, rien d'écrit.
Completion intr_set_last_index(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  if (argc < 2 || !est_regex(argv[0])) return native_throw(vm, ErrorKind::TypeError, u"%SetLastIndex : usage interne");
  Regex* R = static_cast<Regex*>(argv[0].as_obj());
  Property* li = R->find_own(vm.atome(Vm::kLastIndex));
  if (li == nullptr || (li->flags & kAccessor))
    return native_throw(vm, ErrorKind::TypeError, u"%SetLastIndex : lastIndex absent");
  if ((li->flags & kWritable) == 0) return native_throw(vm, ErrorKind::TypeError, u"lastIndex n'est pas inscriptible");
  R->set_own_value(li, argv[1]);
  return native_value(Value::undefined());
}

}  // namespace sshos::web::js
