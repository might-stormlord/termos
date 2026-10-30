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
// RegExp (satellite R4b) : une cellule Regex -- il n'y a pas de primitive RegExp.
enum class Verif : uint8_t { Aucune, Nombre, Chaine, Booleen, Date, Fonction, RegExp };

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
  ErrorProto,   // 12a : Error.prototype (error_proto[0]), où l'amorce pose toString
  RegExpProto,  // satellite R4b : RegExp.prototype (regexp_proto), où l'amorce pose exec et test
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
  {u"ErrorProto", u"Error.prototype"},
  {u"RegExpProto", u"RegExp.prototype"},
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
  StringProtoSlice,             // §15.5.4.13
  StringProtoSubstring,         // §15.5.4.15
  StringProtoToLowerCase,       // §15.5.4.16
  StringProtoToLocaleLowerCase, // §15.5.4.17 -- alias (§20.1 n° 3)
  StringProtoToUpperCase,       // §15.5.4.18
  StringProtoToLocaleUpperCase, // §15.5.4.19 -- alias
  StringProtoTrim,              // §15.5.4.20
  StringProtoSubstr,            // annexe B.2.3
  // --- 11f : Number, Boolean, Math et les globales (ES5.1 §15.1, §15.6-§15.8) ---
  Number,                        // §15.7.1.1, §15.7.2.1 -- DÉFINIT NumberCtor
  NumberProtoToString,           // §15.7.4.2
  NumberProtoToLocaleString,     // §15.7.4.3
  NumberProtoValueOf,            // §15.7.4.4
  NumberProtoToFixed,            // §15.7.4.5 -- receveur contrôlé APRÈS f
  NumberProtoToExponential,      // §15.7.4.6
  NumberProtoToPrecision,        // §15.7.4.7
  Boolean,                       // §15.6.1.1, §15.6.2.1 -- DÉFINIT BooleanCtor
  BooleanProtoToString,          // §15.6.4.2
  BooleanProtoValueOf,           // §15.6.4.3
  MathAbs,                       // §15.8.2.1
  MathAcos,                      // §15.8.2.2
  MathAsin,                      // §15.8.2.3
  MathAtan,                      // §15.8.2.4
  MathAtan2,                     // §15.8.2.5
  MathCeil,                      // §15.8.2.6
  MathCos,                       // §15.8.2.7
  MathExp,                       // §15.8.2.8
  MathFloor,                     // §15.8.2.9
  MathLog,                       // §15.8.2.10
  MathMax,                       // §15.8.2.11
  MathMin,                       // §15.8.2.12
  MathPow,                       // §15.8.2.13
  MathRound,                     // §15.8.2.15
  MathSin,                       // §15.8.2.16
  MathSqrt,                      // §15.8.2.17
  MathTan,                       // §15.8.2.18
  ParseInt,                      // §15.1.2.2
  ParseFloat,                    // §15.1.2.3
  IsNaN,                         // §15.1.2.4
  IsFinite,                      // §15.1.2.5
  DecodeURI,                     // §15.1.3.1
  DecodeURIComponent,            // §15.1.3.2
  EncodeURI,                     // §15.1.3.3
  EncodeURIComponent,            // §15.1.3.4
  Escape,                        // annexe B.2.1
  Unescape,                      // annexe B.2.2
  // --- 12a : les INTRINSÈQUES DE L'AMORCE (porteur Intrinseque, natives_intrinsics.cpp) :
  // `%Nom(…)`, résolues par le compilateur d'amorce, posées NULLE PART (§12.4) ---
  IntrInstall,                   // %Install(porteur, nom, f, longueur)
  IntrInstallCtor,               // %InstallCtor(nom, f, genre, longueur)
  IntrToString,                  // %ToString(x)
  IntrToNumber,                  // %ToNumber(x)
  IntrToObject,                  // %ToObject(x)
  IntrToUint32,                  // %ToUint32(x)
  IntrToInteger,                 // %ToInteger(x)
  IntrCheckCoercible,            // %CheckCoercible(x)
  IntrIsCallable,                // %IsCallable(x)
  IntrThrowTypeError,            // %ThrowTypeError(m)
  IntrThrowRangeError,           // %ThrowRangeError(m)
  IntrNewError,                  // %NewError(genre)
  IntrDefineData,                // %DefineData(o, nom, v, drapeaux)
  // --- 12b : les descripteurs et les habillages ---
  IntrDefineOwn,                 // %DefineOwn(O, P, champs, valeur, ecrivable, getter, setter, enumerable, configurable, jeter)
  IntrGetOwnPropDesc,            // %GetOwnPropDesc(O, P)
  IntrObjectCreate,              // %ObjectCreate(proto)
  IntrOwnEnumerableKeys,         // %OwnEnumerableKeys(o)
  IntrRegisterHelper,            // %RegisterHelper(nom, f)
  IntrDenseAppend,               // %DenseAppend(a, v)
  IntrStringIndexOf,             // %StringIndexOf(s, t, pos)
  IntrStringSlice,               // %StringSlice(s, a, b)
  IntrSplitString,               // %SplitString(s, sep, lim)
  IntrExpandReplacement,         // %ExpandReplacement(rep, trouve, pos, s, caps)
  // --- satellite R4b : RegExp (natives_regexp.cpp) ---
  RegExpProtoToString,           // ES5.1 §15.10.6.4
  IntrIsRegExp,                  // %IsRegExp(x) : [[Class]] "RegExp" -- ne lit AUCUNE propriété
  IntrIsConstructCall,           // %IsConstructCall() : la trame courante a été poussée par `new`
  IntrInstallRegExp,             // %InstallRegExp(f) : le constructeur (amorce seulement)
  IntrRegexCreate,               // %RegexCreate(P, F) : P et F DÉJÀ des chaînes
  IntrRegexExecRaw,              // %RegexExecRaw(R, S, i, mode) : §15.10.6.2 étapes 6 à 15
  // --- satellite R5 : les formes à motif de String.prototype (habillages de l'amorce) ---
  IntrRegexSearch,               // %RegexSearch(R, S, q, fin) : null ou [début, fin, cap1…] -- lastIndex NI lu NI écrit
  IntrSetLastIndex,              // %SetLastIndex(R, v) : [[Put]](R, "lastIndex", v, true)
  // --- 12c : Array (natives_intrinsics.cpp ; Array.prototype est en JavaScript, l'amorce) ---
  Array,                         // §15.4.1-.2 -- DÉFINIT ArrayCtor
  ArrayIsArray,                  // §15.4.3.2
  IntrCanPut,                    // %CanPut(o, k) : [[CanPut]] §8.12.4 (+ §15.4.5.1 4.b), pur
  IntrDeleteOrThrow,             // %DeleteOrThrow(o, k) : [[Delete]](k, true)
  IntrCreateDataIndex,           // %CreateDataIndex(a, i, v) : un indice d'un RÉSULTAT, sans [[Put]]
  IntrSetLengthInternal,         // %SetLengthInternal(a, n) : la `length` d'un RÉSULTAT
  IntrJoinStrings,               // %JoinStrings(parts, sep) : assemblage linéaire
  IntrClassString,               // %ClassString(o) : le natif d'Object.prototype.toString
  IntrIsArray,                   // %IsArray(x) : [[Class]] "Array"
  IntrArrayPushDense,            // %ArrayPushDense(a, v) : vrai ajouté / faux non éligible
  IntrArrayPopDense,             // %ArrayPopDense(a) : [valeur] / undefined non éligible
  IntrArrayShiftDense,           // %ArrayShiftDense(a) : [valeur] / undefined
  IntrArrayUnshiftDense,         // %ArrayUnshiftDense(a, items) : vrai / faux
  IntrArraySliceDense,           // %ArraySliceDense(a, debut, fin) : tableau / undefined
  IntrArraySpliceDense,          // %ArraySpliceDense(a, debut, n, items, len) : tableau / undefined
  IntrArrayReverseDense,         // %ArrayReverseDense(a) : vrai / faux
  IntrArrayIndexOfDense,         // %ArrayIndexOfDense(a, v, depuis, sens, len) : indice, -1 / -2 non éligible
  IntrArrayJoinPrimitives,       // %ArrayJoinPrimitives(a, sep, len) : chaîne / undefined
  // --- 13 : JSON (natives_json.cpp ; JSON.parse et JSON.stringify sont en JavaScript, l'amorce) ---
  IntrJsonParse,                 // %JsonParse(texte) : la grammaire stricte de §15.12.1, itérative
  IntrJsonQuote,                 // %JsonQuote(s) : Quote de §15.12.3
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
Completion nat_string_proto_slice(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_substring(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_substr(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_to_lower_case(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_to_upper_case(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_string_proto_trim(Vm&, const Value&, const Value*, size_t, Interrupt&);

// --- 11f ---
Completion nat_number(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_construct(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_to_locale_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_value_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_to_fixed(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_to_exponential(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_number_proto_to_precision(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_boolean(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_boolean_construct(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_boolean_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_boolean_proto_value_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_abs(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_acos(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_asin(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_atan(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_atan2(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_ceil(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_cos(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_exp(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_floor(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_log(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_max(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_min(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_pow(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_round(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_sin(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_sqrt(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_math_tan(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_parse_int(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_parse_float(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_is_nan(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_is_finite(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_decode_uri(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_decode_uri_component(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_encode_uri(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_encode_uri_component(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_escape(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_unescape(Vm&, const Value&, const Value*, size_t, Interrupt&);

// --- 12a : les intrinsèques de l'amorce ---
Completion intr_install(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_install_ctor(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_to_number(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_to_object(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_to_uint32(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_to_integer(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_check_coercible(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_is_callable(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_throw_type_error(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_throw_range_error(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_new_error(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_define_data(Vm&, const Value&, const Value*, size_t, Interrupt&);
// --- 12b (intr_own_enumerable_keys vit dans natives_object.cpp, à côté de
// `lister` qu'elle partage avec Object.keys ; les quatre de chaînes dans
// natives_string.cpp, à côté de la recherche d'indexOf qu'elles partagent) ---
Completion intr_define_own(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_get_own_prop_desc(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_object_create(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_own_enumerable_keys(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_register_helper(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_dense_append(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_string_index_of(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_string_slice(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_split_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_expand_replacement(Vm&, const Value&, const Value*, size_t, Interrupt&);
// --- satellite R4b (natives_regexp.cpp ; intr_install_regexp dans natives_intrinsics.cpp, à
// côté d'intr_install_ctor dont elle partage les aides de pose) ---
Completion nat_regexp_proto_to_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_is_regexp(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_is_construct_call(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_install_regexp(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_regex_create(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_regex_exec_raw(Vm&, const Value&, const Value*, size_t, Interrupt&);
// --- satellite R5 (natives_regexp.cpp) ---
Completion intr_regex_search(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_set_last_index(Vm&, const Value&, const Value*, size_t, Interrupt&);
// --- 12c (natives_intrinsics.cpp) ---
Completion nat_array(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion nat_array_is_array(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_can_put(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_delete_or_throw(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_create_data_index(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_set_length_internal(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_join_strings(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_class_string(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_is_array(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_push_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_pop_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_shift_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_unshift_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_slice_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_splice_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_reverse_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_index_of_dense(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_array_join_primitives(Vm&, const Value&, const Value*, size_t, Interrupt&);
// --- 13 (natives_json.cpp) ---
Completion intr_json_parse(Vm&, const Value&, const Value*, size_t, Interrupt&);
Completion intr_json_quote(Vm&, const Value&, const Value*, size_t, Interrupt&);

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
  // --- 11f. Number : toFixed convertit f AVANT de contrôler le receveur (§15.7.4.5 étapes 1-3), le natif
  // contrôle donc lui-même ; toExponential et toPrecision contrôlent d'abord (étape 1) : Verif::Nombre.
  // Math et les globales : un argument undefined n'est pas converti, le natif le lit NaN / "undefined". ---
  {NativeId::Number, Porteur::Global, u"Number", nat_number, nat_number_construct, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::NumberCtor},
  {NativeId::NumberProtoToString, Porteur::NumberProto, u"toString", nat_number_proto_to_string, nullptr, 1,
   Verif::Nombre, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::NumberProtoToLocaleString, Porteur::NumberProto, u"toLocaleString", nat_number_proto_to_locale_string, nullptr, 0,
   Verif::Nombre, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::NumberProtoValueOf, Porteur::NumberProto, u"valueOf", nat_number_proto_value_of, nullptr, 0,
   Verif::Nombre, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::NumberProtoToFixed, Porteur::NumberProto, u"toFixed", nat_number_proto_to_fixed, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::NumberProtoToExponential, Porteur::NumberProto, u"toExponential", nat_number_proto_to_exponential, nullptr, 1,
   Verif::Nombre, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::NumberProtoToPrecision, Porteur::NumberProto, u"toPrecision", nat_number_proto_to_precision, nullptr, 1,
   Verif::Nombre, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::Boolean, Porteur::Global, u"Boolean", nat_boolean, nat_boolean_construct, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::BooleanCtor},
  {NativeId::BooleanProtoToString, Porteur::BooleanProto, u"toString", nat_boolean_proto_to_string, nullptr, 0,
   Verif::Booleen, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::BooleanProtoValueOf, Porteur::BooleanProto, u"valueOf", nat_boolean_proto_value_of, nullptr, 0,
   Verif::Booleen, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathAbs, Porteur::Math, u"abs", nat_math_abs, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathAcos, Porteur::Math, u"acos", nat_math_acos, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathAsin, Porteur::Math, u"asin", nat_math_asin, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathAtan, Porteur::Math, u"atan", nat_math_atan, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathAtan2, Porteur::Math, u"atan2", nat_math_atan2, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathCeil, Porteur::Math, u"ceil", nat_math_ceil, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathCos, Porteur::Math, u"cos", nat_math_cos, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathExp, Porteur::Math, u"exp", nat_math_exp, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathFloor, Porteur::Math, u"floor", nat_math_floor, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathLog, Porteur::Math, u"log", nat_math_log, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathMax, Porteur::Math, u"max", nat_math_max, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber}, Coerce::ToNumber, true, Porteur::Aucun},
  {NativeId::MathMin, Porteur::Math, u"min", nat_math_min, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber, Coerce::ToNumber}, Coerce::ToNumber, true, Porteur::Aucun},
  {NativeId::MathPow, Porteur::Math, u"pow", nat_math_pow, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathRound, Porteur::Math, u"round", nat_math_round, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathSin, Porteur::Math, u"sin", nat_math_sin, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathSqrt, Porteur::Math, u"sqrt", nat_math_sqrt, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::MathTan, Porteur::Math, u"tan", nat_math_tan, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ParseInt, Porteur::Global, u"parseInt", nat_parse_int, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::ToString, Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::ParseFloat, Porteur::Global, u"parseFloat", nat_parse_float, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IsNaN, Porteur::Global, u"isNaN", nat_is_nan, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IsFinite, Porteur::Global, u"isFinite", nat_is_finite, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::DecodeURI, Porteur::Global, u"decodeURI", nat_decode_uri, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::DecodeURIComponent, Porteur::Global, u"decodeURIComponent", nat_decode_uri_component, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::EncodeURI, Porteur::Global, u"encodeURI", nat_encode_uri, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::EncodeURIComponent, Porteur::Global, u"encodeURIComponent", nat_encode_uri_component, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::Escape, Porteur::Global, u"escape", nat_escape, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::Unescape, Porteur::Global, u"unescape", nat_unescape, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  // --- 12a. Les intrinsèques : `arite` est le nombre EXACT d'arguments que le
  // compilateur d'amorce exige ; le receveur est toujours undefined (hors pile).
  // Les conversions d'arguments EN PLACE, comme pour tout natif (CallIntrinsic). ---
  {NativeId::IntrInstall, Porteur::Intrinseque, u"Install", intr_install, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrInstallCtor, Porteur::Intrinseque, u"InstallCtor", intr_install_ctor, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrToString, Porteur::Intrinseque, u"ToString", intr_to_string, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrToNumber, Porteur::Intrinseque, u"ToNumber", intr_to_number, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrToObject, Porteur::Intrinseque, u"ToObject", intr_to_object, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToObject}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrToUint32, Porteur::Intrinseque, u"ToUint32", intr_to_uint32, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrToInteger, Porteur::Intrinseque, u"ToInteger", intr_to_integer, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToNumber}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrCheckCoercible, Porteur::Intrinseque, u"CheckCoercible", intr_check_coercible, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsCallable, Porteur::Intrinseque, u"IsCallable", intr_is_callable, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrThrowTypeError, Porteur::Intrinseque, u"ThrowTypeError", intr_throw_type_error, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrThrowRangeError, Porteur::Intrinseque, u"ThrowRangeError", intr_throw_range_error, nullptr, 1,
   Verif::Aucune, Coerce::None, {Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrNewError, Porteur::Intrinseque, u"NewError", intr_new_error, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrDefineData, Porteur::Intrinseque, u"DefineData", intr_define_data, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- 12b. Aucune conversion : l'amorce passe des valeurs déjà au bon type
  // (%ToString, `!!`, un littéral) ; un type faux est un défaut de l'amorce, nommé. ---
  {NativeId::IntrDefineOwn, Porteur::Intrinseque, u"DefineOwn", intr_define_own, nullptr, 10,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrGetOwnPropDesc, Porteur::Intrinseque, u"GetOwnPropDesc", intr_get_own_prop_desc, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrObjectCreate, Porteur::Intrinseque, u"ObjectCreate", intr_object_create, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrOwnEnumerableKeys, Porteur::Intrinseque, u"OwnEnumerableKeys", intr_own_enumerable_keys, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrRegisterHelper, Porteur::Intrinseque, u"RegisterHelper", intr_register_helper, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrDenseAppend, Porteur::Intrinseque, u"DenseAppend", intr_dense_append, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrStringIndexOf, Porteur::Intrinseque, u"StringIndexOf", intr_string_index_of, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrStringSlice, Porteur::Intrinseque, u"StringSlice", intr_string_slice, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrSplitString, Porteur::Intrinseque, u"SplitString", intr_split_string, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrExpandReplacement, Porteur::Intrinseque, u"ExpandReplacement", intr_expand_replacement, nullptr, 5,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- satellite R4b ---
  {NativeId::RegExpProtoToString, Porteur::RegExpProto, u"toString", nat_regexp_proto_to_string, nullptr, 0,
   Verif::RegExp, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsRegExp, Porteur::Intrinseque, u"IsRegExp", intr_is_regexp, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsConstructCall, Porteur::Intrinseque, u"IsConstructCall", intr_is_construct_call, nullptr, 0,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrInstallRegExp, Porteur::Intrinseque, u"InstallRegExp", intr_install_regexp, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrRegexCreate, Porteur::Intrinseque, u"RegexCreate", intr_regex_create, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrRegexExecRaw, Porteur::Intrinseque, u"RegexExecRaw", intr_regex_exec_raw, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- satellite R5 ---
  {NativeId::IntrRegexSearch, Porteur::Intrinseque, u"RegexSearch", intr_regex_search, nullptr, 4,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrSetLastIndex, Porteur::Intrinseque, u"SetLastIndex", intr_set_last_index, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- 12c. `Array` : [[Call]] et [[Construct]] identiques (§15.4.1.1) ; aucun argument converti
  // (un seul NOMBRE est une longueur, tout le reste des éléments). Les intrinsèques : la clé de
  // %CanPut et %DeleteOrThrow convertie ToString (un indice nombre, pur) ; les autres reçoivent
  // des valeurs déjà au bon type, un type faux est un défaut de l'amorce, nommé. ---
  {NativeId::Array, Porteur::Global, u"Array", nat_array, nat_array, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::ArrayCtor},
  {NativeId::ArrayIsArray, Porteur::ArrayCtor, u"isArray", nat_array_is_array, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrCanPut, Porteur::Intrinseque, u"CanPut", intr_can_put, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::None, Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrDeleteOrThrow, Porteur::Intrinseque, u"DeleteOrThrow", intr_delete_or_throw, nullptr, 2,
   Verif::Aucune, Coerce::None, {Coerce::None, Coerce::ToString}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrCreateDataIndex, Porteur::Intrinseque, u"CreateDataIndex", intr_create_data_index, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrSetLengthInternal, Porteur::Intrinseque, u"SetLengthInternal", intr_set_length_internal, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrJoinStrings, Porteur::Intrinseque, u"JoinStrings", intr_join_strings, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrClassString, Porteur::Intrinseque, u"ClassString", intr_class_string, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrIsArray, Porteur::Intrinseque, u"IsArray", intr_is_array, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayPushDense, Porteur::Intrinseque, u"ArrayPushDense", intr_array_push_dense, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayPopDense, Porteur::Intrinseque, u"ArrayPopDense", intr_array_pop_dense, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayShiftDense, Porteur::Intrinseque, u"ArrayShiftDense", intr_array_shift_dense, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayUnshiftDense, Porteur::Intrinseque, u"ArrayUnshiftDense", intr_array_unshift_dense, nullptr, 2,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArraySliceDense, Porteur::Intrinseque, u"ArraySliceDense", intr_array_slice_dense, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArraySpliceDense, Porteur::Intrinseque, u"ArraySpliceDense", intr_array_splice_dense, nullptr, 5,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayReverseDense, Porteur::Intrinseque, u"ArrayReverseDense", intr_array_reverse_dense, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayIndexOfDense, Porteur::Intrinseque, u"ArrayIndexOfDense", intr_array_index_of_dense, nullptr, 5,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrArrayJoinPrimitives, Porteur::Intrinseque, u"ArrayJoinPrimitives", intr_array_join_primitives, nullptr, 3,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  // --- 13. Aucune conversion : l'habillage passe une chaîne déjà convertie (%ToString). Les deux
  // n'écrivent que dans des objets NEUFS : rejouables. ---
  {NativeId::IntrJsonParse, Porteur::Intrinseque, u"JsonParse", intr_json_parse, nullptr, 1,
   Verif::Aucune, Coerce::None, {}, Coerce::None, true, Porteur::Aucun},
  {NativeId::IntrJsonQuote, Porteur::Intrinseque, u"JsonQuote", intr_json_quote, nullptr, 1,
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

// LES CONSTANTES (ES5.1 §15.7.3.2-.6, §15.8.1.1-.8) : des propriétés de DONNÉES aux drapeaux 0 (ni
// inscriptibles, ni énumérables, ni configurables), posées par l'installateur APRÈS les natifs, quand
// tous les porteurs existent. Taille déduite (§6.3).
struct Constante { Porteur porteur; std::u16string_view nom; double valeur; };
inline constexpr Constante kConstantes[] = {
  {Porteur::NumberCtor, u"MAX_VALUE", 1.7976931348623157e308},
  {Porteur::NumberCtor, u"MIN_VALUE", 5e-324},
  {Porteur::NumberCtor, u"NaN", __builtin_nan("")},
  {Porteur::NumberCtor, u"NEGATIVE_INFINITY", -__builtin_inf()},
  {Porteur::NumberCtor, u"POSITIVE_INFINITY", __builtin_inf()},
  {Porteur::Math, u"E", 2.7182818284590452354},
  {Porteur::Math, u"LN10", 2.302585092994046},
  {Porteur::Math, u"LN2", 0.6931471805599453},
  {Porteur::Math, u"LOG2E", 1.4426950408889634},
  {Porteur::Math, u"LOG10E", 0.4342944819032518},
  {Porteur::Math, u"PI", 3.1415926535897932385},
  {Porteur::Math, u"SQRT1_2", 0.7071067811865476},
  {Porteur::Math, u"SQRT2", 1.4142135623730951},
};

// --- les aides des natifs (native.cpp) ------------------------------------------
[[nodiscard]] Completion native_value(const Value& v);       // Normal
[[nodiscard]] Completion native_heap_refusal();              // Abort(Heap) : le répartiteur décide du rejeu
// LEVER : Throw avec l'erreur NOMMÉE, ou Abort(Heap) si elle ne s'alloue pas.
// ⚠️ Comme native_heap_refusal : AVANT toute écriture sur un objet préexistant.
[[nodiscard]] Completion native_throw(Vm& vm, ErrorKind k, std::u16string_view message);

}  // namespace sshos::web::js
