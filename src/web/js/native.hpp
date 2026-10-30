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
  // --- 11c : Object et Object.prototype (ES5.1 §15.2) ---
  Object,                       // §15.2.1.1, §15.2.2.1 -- DÉFINIT ObjectCtor
  ObjectGetPrototypeOf,         // §15.2.3.2
  ObjectGetOwnPropertyNames,    // §15.2.3.4
  ObjectKeys,                   // §15.2.3.14
  ObjectPreventExtensions,      // §15.2.3.10
  ObjectSeal,                   // §15.2.3.8
  ObjectFreeze,                 // §15.2.3.9
  ObjectIsExtensible,           // §15.2.3.13
  ObjectIsSealed,               // §15.2.3.11
  ObjectIsFrozen,               // §15.2.3.12
  ObjectProtoHasOwnProperty,    // §15.2.4.5
  ObjectProtoIsPrototypeOf,     // §15.2.4.6
  ObjectProtoPropertyIsEnumerable,   // §15.2.4.7
  ObjectProtoValueOf,           // §15.2.4.4
  // --- 11d : Function.prototype (ES5.1 §15.3.4) ; call, apply et Function sont
  // des INTRINSÈQUES (IntrinsicId), reconnues par le répartiteur ---
  FunctionProtoBind,            // §15.3.4.5
  FunctionProtoToString,        // §15.3.4.2
  // --- 11e : String et String.prototype (ES5.1 §15.5) ---
  String,                       // §15.5.1.1, §15.5.2.1 -- DÉFINIT StringCtor
  StringFromCharCode,           // §15.5.3.2
  StringProtoToString,          // §15.5.4.2
  StringProtoValueOf,           // §15.5.4.3
  StringProtoCharAt,            // §15.5.4.4
  StringProtoCharCodeAt,        // §15.5.4.5
  StringProtoConcat,            // §15.5.4.6
  StringProtoIndexOf,           // §15.5.4.7
  StringProtoLastIndexOf,       // §15.5.4.8
  StringProtoLocaleCompare,     // §15.5.4.9
  StringProtoMatch,             // §15.5.4.10 -- refus nommé (satellite)
  StringProtoSearch,            // §15.5.4.12 -- refus nommé (satellite)
  StringProtoSlice,             // §15.5.4.13
  StringProtoSubstring,         // §15.5.4.15
  StringProtoToLowerCase,       // §15.5.4.16
  StringProtoToLocaleLowerCase, // §15.5.4.17 -- alias (§20.1 n° 3)
  StringProtoToUpperCase,       // §15.5.4.18
  StringProtoToLocaleUpperCase, // §15.5.4.19 -- alias
  StringProtoTrim,              // §15.5.4.20
  StringProtoSubstr,            // annexe B.2.3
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
Completion nat_object(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_get_prototype_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_get_own_property_names(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_keys(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_prevent_extensions(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_seal(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_freeze(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_is_extensible(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_is_sealed(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_is_frozen(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_has_own_property(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_is_prototype_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_property_is_enumerable(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_object_proto_value_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_function_proto_bind(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_function_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);

Completion nat_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_construct(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_from_char_code(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_value_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_char_at(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_char_code_at(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_concat(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_index_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_last_index_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_locale_compare(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_match(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_search(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_slice(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_substring(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_substr(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_to_lower_case(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_to_upper_case(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_trim(Vm&, const Value&, const Value*, size_t, Interrupt&);

inline constexpr NativeEntry kNatives[] = {
  {NativeId::FunctionPrototype, Porteur::Special, u"", nat_function_prototype, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoToString, Porteur::ObjectProto, u"toString", nat_object_proto_to_string, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // `Object` : [[Call]] et [[Construct]] identiques (ToObject, ou un objet neuf).
  {NativeId::Object, Porteur::Global, u"Object", nat_object, nat_object, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::ObjectCtor},
  {NativeId::ObjectGetPrototypeOf, Porteur::ObjectCtor, u"getPrototypeOf", nat_object_get_prototype_of, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectGetOwnPropertyNames, Porteur::ObjectCtor, u"getOwnPropertyNames", nat_object_get_own_property_names,
   nullptr, 1, Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectKeys, Porteur::ObjectCtor, u"keys", nat_object_keys, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectPreventExtensions, Porteur::ObjectCtor, u"preventExtensions", nat_object_prevent_extensions,
   nullptr, 1, Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectSeal, Porteur::ObjectCtor, u"seal", nat_object_seal, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectFreeze, Porteur::ObjectCtor, u"freeze", nat_object_freeze, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectIsExtensible, Porteur::ObjectCtor, u"isExtensible", nat_object_is_extensible, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectIsSealed, Porteur::ObjectCtor, u"isSealed", nat_object_is_sealed, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectIsFrozen, Porteur::ObjectCtor, u"isFrozen", nat_object_is_frozen, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // ES5.1 §15.2.4.5 : ToString(V) (étape 1) AVANT ToObject(this) (étape 2) --
  // l'argument converti par le répartiteur, le receveur BRUT (le natif fait
  // ToObject lui-même, sans allouer).
  {NativeId::ObjectProtoHasOwnProperty, Porteur::ObjectProto, u"hasOwnProperty", nat_object_proto_has_own_property,
   nullptr, 1, Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoIsPrototypeOf, Porteur::ObjectProto, u"isPrototypeOf", nat_object_proto_is_prototype_of,
   nullptr, 1, Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoPropertyIsEnumerable, Porteur::ObjectProto, u"propertyIsEnumerable",
   nat_object_proto_property_is_enumerable, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ObjectProtoValueOf, Porteur::ObjectProto, u"valueOf", nat_object_proto_value_of, nullptr, 0,
   Verif::Aucune, Coerce::ToObject, {}, Coerce::None, true, Porteur::Aucun},
  // ES5.1 §15.3.4.5 : « If IsCallable(Target) is false, throw a TypeError » est
  // l'étape 2 -- le contrôle du receveur ; aucun argument converti.
  {NativeId::FunctionProtoBind, Porteur::FunctionProto, u"bind", nat_function_proto_bind, nullptr, 1,
   Verif::Fonction, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::FunctionProtoToString, Porteur::FunctionProto, u"toString", nat_function_proto_to_string, nullptr, 0,
   Verif::Fonction, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- 11e : String. Le receveur des génériques : ToString (avec CheckObjectCoercible) ;
  // toString et valueOf ne le sont pas (Verif::Chaine). ---
  // `String()` est "" mais `String(undefined)` est "undefined" : l'argument undefined n'est pas converti, argc décide.
  {NativeId::String, Porteur::Global, u"String", nat_string, nat_string_construct, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::StringCtor},
  {NativeId::StringFromCharCode, Porteur::StringCtor, u"fromCharCode", nat_string_from_char_code, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber}, Coerce::ToNumber, true, Porteur::Aucun},
  {NativeId::StringProtoToString, Porteur::StringProto, u"toString", nat_string_proto_to_string, nullptr, 0,
   Verif::Chaine, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoValueOf, Porteur::StringProto, u"valueOf", nat_string_proto_value_of, nullptr, 0,
   Verif::Chaine, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoCharAt, Porteur::StringProto, u"charAt", nat_string_proto_char_at, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoCharCodeAt, Porteur::StringProto, u"charCodeAt", nat_string_proto_char_code_at, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoConcat, Porteur::StringProto, u"concat", nat_string_proto_concat, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToString, Coerce::ToString, Coerce::ToString, Coerce::ToString, Coerce::ToString, Coerce::ToString, Coerce::ToString}, Coerce::ToString, true, Porteur::Aucun},
  {NativeId::StringProtoIndexOf, Porteur::StringProto, u"indexOf", nat_string_proto_index_of, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToString, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoLastIndexOf, Porteur::StringProto, u"lastIndexOf", nat_string_proto_last_index_of, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToString, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoLocaleCompare, Porteur::StringProto, u"localeCompare", nat_string_proto_locale_compare, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  // ⚠️ RETIRÉ PAR R5 (satellite RegExp) : refus nommé, sans cas -- `match` ET `search` (la ligne suivante).
  {NativeId::StringProtoMatch, Porteur::StringProto, u"match", nat_string_proto_match, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoSearch, Porteur::StringProto, u"search", nat_string_proto_search, nullptr, 1,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoSlice, Porteur::StringProto, u"slice", nat_string_proto_slice, nullptr, 2,
   Verif::Aucune, Coerce::ToString, {Coerce::ToNumber, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoSubstring, Porteur::StringProto, u"substring", nat_string_proto_substring, nullptr, 2,
   Verif::Aucune, Coerce::ToString, {Coerce::ToNumber, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoToLowerCase, Porteur::StringProto, u"toLowerCase", nat_string_proto_to_lower_case, nullptr, 0,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoToLocaleLowerCase, Porteur::StringProto, u"toLocaleLowerCase", nat_string_proto_to_lower_case, nullptr, 0,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoToUpperCase, Porteur::StringProto, u"toUpperCase", nat_string_proto_to_upper_case, nullptr, 0,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoToLocaleUpperCase, Porteur::StringProto, u"toLocaleUpperCase", nat_string_proto_to_upper_case, nullptr, 0,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoTrim, Porteur::StringProto, u"trim", nat_string_proto_trim, nullptr, 0,
   Verif::Aucune, Coerce::ToString, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::StringProtoSubstr, Porteur::StringProto, u"substr", nat_string_proto_substr, nullptr, 2,
   Verif::Aucune, Coerce::ToString, {Coerce::ToNumber, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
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
[[nodiscard]] Completion native_value(const Value& v);       // Normal
[[nodiscard]] Completion native_heap_refusal();              // Abort(Heap) : le répartiteur décide du rejeu
// LEVER : Throw avec l'erreur NOMMÉE, ou Abort(Heap) si elle ne s'alloue pas.
// ⚠️ Comme native_heap_refusal : AVANT toute écriture sur un objet préexistant.
[[nodiscard]] Completion native_throw(Vm& vm, ErrorKind k, std::u16string_view message);

}  // namespace sshos::web::js
