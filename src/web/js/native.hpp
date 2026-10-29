// src/web/js/native.hpp -- LES NATIFS C++ (§9.5 de la spec) : le vocabulaire de
// conversion, la table, et la déclaration de chaque natif. ⚠️ C'EST LA SEULE
// DÉFINITION de NativeEntry et de kNatives.
//
// ⚠️ LÉGER PAR CONSTRUCTION (R9) : il n'inclut que value.hpp et
// web/engine/interrupt.hpp, et DÉCLARE D'AVANCE Vm, Completion et ErrorKind --
// le pont (phase C) l'inclura pour `Coerce` sans tirer la machine. C'est
// vm.hpp qui inclut native.hpp, jamais l'inverse.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/value.hpp"

namespace sshos::web::js {

class Vm;
struct Completion;
enum class ErrorKind : uint8_t;

// LE VOCABULAIRE DE CONVERSION -- UN SEUL, deux porteurs : NativeEntry (ici) et
// Foreign::arg_spec (phase C, §13.1). Appliqué par le RÉPARTITEUR (vm.cpp) avec
// le mécanisme de trame du §9.4, JAMAIS par le natif.
//  - ToString / ToNumber : un OBJET passe par ToPrimitive (indication String /
//    Number : du JS peut tourner), puis la primitive est convertie. ⚠️ UN
//    ARGUMENT `undefined` (ou absent) N'EST PAS CONVERTI : le natif le reçoit
//    tel quel et applique la règle de la norme -- `slice(0, undefined)` prend
//    la longueur, `slice(0, NaN)` prend 0, et après ToNumber les deux seraient
//    NaN. Le natif convertit lui-même undefined quand la norme le veut
//    (`indexOf(undefined)` cherche "undefined") -- c'est pur, sans JS.
//  - ToString sur le RECEVEUR inclut CheckObjectCoercible : null/undefined ->
//    TypeError nommée (ES5.1 §15.5.4.x, étape 1).
//  - ToObject : une primitive -> une Box ; null/undefined -> TypeError. Jamais de JS.
enum class Coerce : uint8_t { None, ToString, ToNumber, ToObject };

// LE CONTRÔLE DE TYPE DU RECEVEUR, fait par le répartiteur AVANT toute conversion
// d'argument (ES5.1 §15.7.4.6-.7 : « Let x be this Number value » est l'étape 1).
// Pur ; une primitive OU une Box de la bonne classe passe ; TypeError nommée
// sinon (« Number.prototype.toPrecision exige un nombre »).
enum class Verif : uint8_t { Aucune, Nombre, Chaine, Booleen, Date, Fonction };

// OÙ L'INSTALLATEUR (Vm::installer_natifs) POSE UN NATIF. `Intrinseque` : un
// `%nom` de l'amorce (12a), posé NULLE PART -- le compilateur d'amorce le
// résout par son nom. `Special` : créé à part par le constructeur de la Vm.
// Un porteur de la forme « …Ctor » est DÉFINI par une ligne antérieure (le
// constructeur lui-même, champ `definit`) : vérifié par static_assert.
enum class Porteur : uint8_t {
  Aucun, Special, Intrinseque, Global,
  ObjectCtor, ObjectProto, FunctionProto, ArrayCtor, ArrayProto,
  StringCtor, StringProto, NumberCtor, NumberProto, BooleanCtor, BooleanProto,
  Math, Json, DateCtor, DateProto, Console,
  kCount
};
inline constexpr size_t kPorteurCount = static_cast<size_t>(Porteur::kCount);

// Le nom d'un porteur tel que l'amorce l'écrit (`%Install("ArrayProto", …)`) et
// tel qu'un message le rend (« Array.prototype »). Taille déduite (§6.3).
struct NomDePorteur { std::u16string_view amorce; std::u16string_view affiche; };
inline constexpr NomDePorteur kNomsDePorteurs[] = {
  {u"", u""}, {u"", u""}, {u"", u""}, {u"Global", u""},
  {u"ObjectCtor", u"Object"}, {u"ObjectProto", u"Object.prototype"},
  {u"FunctionProto", u"Function.prototype"}, {u"ArrayCtor", u"Array"},
  {u"ArrayProto", u"Array.prototype"}, {u"StringCtor", u"String"},
  {u"StringProto", u"String.prototype"}, {u"NumberCtor", u"Number"},
  {u"NumberProto", u"Number.prototype"}, {u"BooleanCtor", u"Boolean"},
  {u"BooleanProto", u"Boolean.prototype"},
  {u"Math", u"Math"}, {u"Json", u"JSON"}, {u"DateCtor", u"Date"},
  {u"DateProto", u"Date.prototype"}, {u"Console", u"console"},
};
static_assert(std::size(kNomsDePorteurs) == kPorteurCount, "un porteur sans son nom NE COMPILE PAS");

using Native = Completion (*)(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt& in);

// UNE LIGNE PAR NATIF ; son rang EST son NativeId (static_assert ci-dessous).
// Chaque tâche ajoute les siens EN FIN, juste avant kCount.
enum class NativeId : uint16_t {
  FunctionPrototype,      // Function.prototype lui-même : rend undefined (ES5.1 §15.3.4)
  ObjectProtoToString,    // ES5.1 §15.2.4.2
  kCount
};

struct NativeEntry {
  NativeId id;                     // = son rang dans kNatives
  Porteur porteur;
  std::u16string_view nom;         // la propriété posée (ou l'intrinsèque, sans `%`)
  Native fn;                       // [[Call]]
  Native construire;               // [[Construct]] ; nullptr : TypeError « … n'est pas un constructeur »
  uint8_t arite;                   // la propriété `length` (non inscriptible, §12.9)
  Verif receveur_verifie;
  Coerce receveur;
  std::array<Coerce, 7> arguments; // 7 : Date.UTC et new Date(y, m, d, h, mi, s, ms)
  Coerce reste;                    // au-delà du 7e : Math.max(…), concat(…)
  // ALLOUER D'ABORD, ÉCRIRE ENSUITE tenu (R6) : un refus du tas se REJOUE
  // (refus_du_tas). Faux : Abort(Heap) direct (tas_epuise), et le natif est
  // ajouté à la liste des exceptions nommées du §9.2.
  bool rejouable;
  Porteur definit;                 // un constructeur DÉFINIT son porteur ; sinon Aucun
};

// --- les natifs : déclarés ici, définis dans natives_*.cpp ---------------------
Completion nat_function_prototype(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);

inline constexpr NativeEntry kNatives[] = {
  {NativeId::FunctionPrototype, Porteur::Special, u"", nat_function_prototype, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoToString, Porteur::ObjectProto, u"toString", nat_object_proto_to_string, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
};
inline constexpr size_t kNativeCount = std::size(kNatives);
static_assert(kNativeCount == static_cast<size_t>(NativeId::kCount), "un NativeId sans sa ligne NE COMPILE PAS");

// ⚠️ LA TAILLE DÉDUITE FERME LA LIGNE MANQUANTE, PAS DEUX LIGNES INVERSÉES (la
// leçon de opcode.hpp) : chaque ligne porte son id, et l'id doit être son rang.
constexpr bool natifs_bien_ranges() {
  for (size_t i = 0; i < kNativeCount; ++i)
    if (static_cast<size_t>(kNatives[i].id) != i) return false;
  return true;
}
static_assert(natifs_bien_ranges(), "une ligne de kNatives déplacée ou permutée");

constexpr bool est_un_porteur_de_constructeur(Porteur p) {
  return p == Porteur::ObjectCtor || p == Porteur::ArrayCtor || p == Porteur::StringCtor ||
         p == Porteur::NumberCtor || p == Porteur::BooleanCtor || p == Porteur::DateCtor;
}
// Un natif posé sur `Object` (Object.keys) suit la ligne qui CRÉE `Object`.
constexpr bool porteurs_definis_avant() {
  for (size_t i = 0; i < kNativeCount; ++i) {
    if (!est_un_porteur_de_constructeur(kNatives[i].porteur)) continue;
    bool vu = false;
    for (size_t j = 0; j < i && !vu; ++j) vu = kNatives[j].definit == kNatives[i].porteur;
    if (!vu) return false;
  }
  return true;
}
static_assert(porteurs_definis_avant(), "un natif statique avant son constructeur");

// LE LIEN CONSTRUCTEUR <-> PROTOTYPE (ES5.1 §15.2.3.1, §15.4.3.1, §15.5.3.1,
// §15.6.3.1, §15.7.3.1, §15.9.4.1 ; et les §15.x.4.1 pour `constructor`). Pour la
// ligne de kNatives dont `definit` vaut `ctor`, l'installateur pose
// `C.prototype = porteurs_[proto]` (drapeaux 0 : ni inscriptible, ni énumérable,
// ni configurable) et `porteurs_[proto].constructor = C` (kWritable | kConfigurable).
// Une ligne de cette table sans ligne `definit` correspondante (le constructeur
// d'une tâche ultérieure) n'a aucun effet. Taille déduite (§6.3).
struct LienDeConstructeur { Porteur ctor; Porteur proto; };
inline constexpr LienDeConstructeur kLiensDeConstructeurs[] = {
  {Porteur::ObjectCtor, Porteur::ObjectProto},   {Porteur::ArrayCtor, Porteur::ArrayProto},
  {Porteur::StringCtor, Porteur::StringProto},   {Porteur::NumberCtor, Porteur::NumberProto},
  {Porteur::BooleanCtor, Porteur::BooleanProto}, {Porteur::DateCtor, Porteur::DateProto},
};

// --- les aides des natifs (native.cpp) ------------------------------------------
// ⚠️ `native_throw` (lever une erreur NOMMÉE) naît en 11c, avec son premier appelant
// (`figer`) : la déclaration anticipée d'ErrorKind ci-dessus est pour elle.
[[nodiscard]] Completion native_value(const Value& v);       // Normal
[[nodiscard]] Completion native_heap_refusal();              // Abort(Heap) : le répartiteur décide du rejeu

}  // namespace sshos::web::js
