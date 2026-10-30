// src/web/js/noms_connus.hpp -- LE REFUS NOMMÉ (§5.2, §12.2) : les noms postérieurs
// à ES5.1 qu'une page réelle teste ou appelle -- une LISTE EXPLICITE (D.2 m18 : le
// domaine « noms d'ES5.1 non implémentés » est vide par la décision 1). ⚠️ AUCUNE SOUCHE : cette table n'est
// lue QUE par la rédaction d'un message (TypeError « n'est pas une fonction »,
// ReferenceError d'un global) ; `'find' in Array.prototype` reste FAUX, et un
// polyfill s'installe. Taille déduite de l'initialisateur (§6.3).
#pragma once
#include <string_view>
#include "web/js/native.hpp"

namespace sshos::web::js {

struct NomConnu { Porteur porteur; std::u16string_view nom; std::u16string_view edition; };

inline constexpr NomConnu kNomsConnus[] = {
  {Porteur::Global, u"Symbol", u"ES2015"}, {Porteur::Global, u"Map", u"ES2015"},
  {Porteur::Global, u"Set", u"ES2015"}, {Porteur::Global, u"WeakMap", u"ES2015"},
  {Porteur::Global, u"WeakSet", u"ES2015"}, {Porteur::Global, u"Promise", u"ES2015"},
  {Porteur::Global, u"Proxy", u"ES2015"}, {Porteur::Global, u"Reflect", u"ES2015"},
  {Porteur::Global, u"ArrayBuffer", u"ES2015"}, {Porteur::Global, u"Uint8Array", u"ES2015"},
  {Porteur::Global, u"globalThis", u"ES2020"}, {Porteur::Global, u"BigInt", u"ES2020"},
  {Porteur::Global, u"Intl", u"ECMA-402"},
  {Porteur::ObjectCtor, u"assign", u"ES2015"}, {Porteur::ObjectCtor, u"setPrototypeOf", u"ES2015"},
  {Porteur::ObjectCtor, u"is", u"ES2015"}, {Porteur::ObjectCtor, u"entries", u"ES2017"},
  {Porteur::ObjectCtor, u"values", u"ES2017"}, {Porteur::ObjectCtor, u"fromEntries", u"ES2019"},
  {Porteur::ObjectCtor, u"getOwnPropertyDescriptors", u"ES2017"},
  {Porteur::ArrayCtor, u"from", u"ES2015"}, {Porteur::ArrayCtor, u"of", u"ES2015"},
  {Porteur::ArrayProto, u"find", u"ES2015"}, {Porteur::ArrayProto, u"findIndex", u"ES2015"},
  {Porteur::ArrayProto, u"fill", u"ES2015"}, {Porteur::ArrayProto, u"includes", u"ES2016"},
  {Porteur::ArrayProto, u"entries", u"ES2015"}, {Porteur::ArrayProto, u"keys", u"ES2015"},
  {Porteur::ArrayProto, u"values", u"ES2015"}, {Porteur::ArrayProto, u"copyWithin", u"ES2015"},
  {Porteur::ArrayProto, u"flat", u"ES2019"}, {Porteur::ArrayProto, u"flatMap", u"ES2019"},
  {Porteur::ArrayProto, u"at", u"ES2022"},
  {Porteur::StringCtor, u"fromCodePoint", u"ES2015"}, {Porteur::StringCtor, u"raw", u"ES2015"},
  {Porteur::StringProto, u"startsWith", u"ES2015"}, {Porteur::StringProto, u"endsWith", u"ES2015"},
  {Porteur::StringProto, u"includes", u"ES2015"}, {Porteur::StringProto, u"repeat", u"ES2015"},
  {Porteur::StringProto, u"codePointAt", u"ES2015"}, {Porteur::StringProto, u"normalize", u"ES2015"},
  {Porteur::StringProto, u"padStart", u"ES2017"}, {Porteur::StringProto, u"padEnd", u"ES2017"},
  {Porteur::StringProto, u"trimStart", u"ES2019"}, {Porteur::StringProto, u"trimEnd", u"ES2019"},
  {Porteur::StringProto, u"replaceAll", u"ES2021"}, {Porteur::StringProto, u"matchAll", u"ES2020"},
  {Porteur::StringProto, u"at", u"ES2022"},
  {Porteur::NumberCtor, u"isInteger", u"ES2015"}, {Porteur::NumberCtor, u"isFinite", u"ES2015"},
  {Porteur::NumberCtor, u"isNaN", u"ES2015"}, {Porteur::NumberCtor, u"isSafeInteger", u"ES2015"},
  {Porteur::NumberCtor, u"parseFloat", u"ES2015"}, {Porteur::NumberCtor, u"parseInt", u"ES2015"},
  {Porteur::Math, u"trunc", u"ES2015"}, {Porteur::Math, u"sign", u"ES2015"},
  {Porteur::Math, u"cbrt", u"ES2015"}, {Porteur::Math, u"log2", u"ES2015"},
  {Porteur::Math, u"log10", u"ES2015"}, {Porteur::Math, u"hypot", u"ES2015"},
  {Porteur::Math, u"imul", u"ES2015"}, {Porteur::Math, u"clz32", u"ES2015"},
  {Porteur::Math, u"fround", u"ES2015"},
};

}  // namespace sshos::web::js
