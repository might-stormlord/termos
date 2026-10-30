// src/web/js/natives_object.cpp -- LES NATIFS D'Object (ES5.1 §15.2).
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : il ne reçoit que des
// valeurs converties par le répartiteur, et il écrit par les MUTATEURS
// d'Obj, jamais par un champ (R6).
#include <string>
#include <string_view>
#include <vector>

#include "web/js/native.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

// [[Class]] (ES5.1 §8.6.2), lu sur la FORME de la cellule : aucune propriété
// lue, donc aucun accesseur appelé.
std::u16string_view classe_de(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return u"Undefined";
    case Type::Null: return u"Null";
    // Une PRIMITIVE : sa classe SANS l'envelopper (étape 3, ToObject, n'a pas
    // d'effet observable autre que la classe).
    case Type::Bool: return u"Boolean";
    case Type::Number: return u"Number";
    case Type::String: return u"String";
    case Type::Function: return u"Function";
    case Type::Object: break;
  }
  const Obj* o = v.as_obj();
  switch (o->cell_kind()) {
    case CellKind::Arr: return u"Array";
    case CellKind::Fun: return u"Function";
    case CellKind::Args: return u"Arguments";
    case CellKind::Regex: return u"RegExp";   // littéral, `new RegExp`, et RegExp.prototype (ES5.1 §15.10.6)
    case CellKind::Box:
      switch (static_cast<const Box*>(o)->box_class()) {
        case BoxClass::Number: return u"Number";
        case BoxClass::String: return u"String";
        case BoxClass::Boolean: return u"Boolean";
        case BoxClass::Date: return u"Date";
        case BoxClass::Error: return u"Error";
        case BoxClass::Math: return u"Math";
        case BoxClass::Json: return u"JSON";
      }
      break;
    case CellKind::Obj:
    case CellKind::Str:
    case CellKind::Env:
    case CellKind::Chunk: break;
  }
  return u"Object";
}

Completion interrompu() { return Completion{Completion::Kind::Interrupted, Value(), AbortCause::None}; }

// Un Obj en Value : une fonction reste une fonction (typeof).
Value valeur_objet(Obj* o) {
  if (o->cell_kind() == CellKind::Fun) return Value::function(static_cast<Fun*>(o));
  return Value::object(o);
}

// LA CHAÎNE D'UNE Box String, ou nullptr : ses propriétés VIRTUELLES (`length`
// et les indices < length, ES5.1 §15.5.5.1-.2) -- le jumeau de chaine_de_box (vm.cpp).
const Str* chaine_virtuelle(const Obj* o) {
  if (o->cell_kind() != CellKind::Box) return nullptr;
  const Box* b = static_cast<const Box*>(o);
  return b->box_class() == BoxClass::String ? b->primitive_value().as_str() : nullptr;
}

// Un indice de tableau : décimal canonique, < 2^32 - 1 (ES5.1 §15.4) -- le
// jumeau d'indice_de_tableau (vm.cpp) et de parse_array_index (object.cpp),
// tous deux dans un espace anonyme.
bool indice(const Str* k, uint32_t& out) {
  const size_t n = k->length();
  if (n == 0 || n > 10) return false;
  if (n > 1 && k->unit_at(0) == u'0') return false;
  uint64_t v = 0;
  for (size_t i = 0; i < n; ++i) {
    const char16_t c = k->unit_at(i);
    if (c < u'0' || c > u'9') return false;
    v = v * 10 + static_cast<uint64_t>(c - u'0');
  }
  if (v >= 4294967295ull) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

Str* cle_decimale(Heap& h, uint32_t i) {
  const std::string dec = std::to_string(i);
  return h.new_string(std::u16string(dec.begin(), dec.end()));
}

// getOwnPropertyNames (`toutes`) et keys (les seules énumérables), ES5.1
// §15.2.3.4 et §15.2.3.14, dans l'ordre des navigateurs : les indices virtuels
// (partie dense d'un Arr, unités d'une Box String), les clés d'indice de props_
// en ordre numérique, `length` (virtuel, jamais énumérable), puis le reste en
// ordre d'insertion. Un tableau NEUF : interrompre ou refuser n'a aucun effet
// visible (le tableau à moitié fait est un déchet), d'où le `Interrupted` permis.
Completion lister(Vm& vm, const Value* argv, size_t argc, bool toutes, Interrupt& in) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError,
                                          toutes ? u"Object.getOwnPropertyNames exige un objet" : u"Object.keys exige un objet");
  Obj* x = o.as_obj();
  Heap& h = vm.heap();
  Arr* r = h.new_array(vm.intrinsics().array_proto);
  if (r == nullptr) return native_heap_refusal();
  uint32_t n = 0;
  size_t virtuels = 0;
  bool longueur = false;
  if (x->cell_kind() == CellKind::Arr) {
    virtuels = static_cast<Arr*>(x)->dense().size();
    longueur = true;
  } else if (const Str* s = chaine_virtuelle(x)) {
    virtuels = s->length();
    longueur = true;
  }
  for (size_t i = 0; i < virtuels; ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    Str* k = cle_decimale(h, static_cast<uint32_t>(i));
    if (k == nullptr || !r->put_index(h, n++, Value::string(k))) return native_heap_refusal();
  }
  size_t nb_indices = 0;
  const std::vector<uint32_t> ordre = x->own_keys_in_order(nb_indices);
  for (size_t j = 0; j < ordre.size(); ++j) {
    if ((j & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    if (j == nb_indices && toutes && longueur &&
        !r->put_index(h, n++, Value::string(vm.atome(Vm::kLength))))
      return native_heap_refusal();
    const Property& p = x->own_at(ordre[j]);
    if (p.flags & kUninit) continue;
    if (!toutes && !(p.flags & kEnumerable)) continue;
    if (!r->put_index(h, n++, Value::string(p.key))) return native_heap_refusal();
  }
  // `length` après TOUTES les positions si aucune ne suit les indices.
  if (nb_indices == ordre.size() && toutes && longueur &&
      !r->put_index(h, n++, Value::string(vm.atome(Vm::kLength))))
    return native_heap_refusal();
  return native_value(Value::object(r));
}

// GELER OU SCELLER (ES5.1 §15.2.3.8-.9). ALLOUER D'ABORD, ÉCRIRE ENSUITE (R6) :
// la partie dense d'un Arr devient des propriétés (despecialiser : TOUTES ses
// clés et ses réserves avant la première copie) ; si elle échoue, RIEN n'est
// écrit et le répartiteur rejoue l'instruction (rejouable = true). Ensuite
// seulement les drapeaux -- qui n'allouent pas.
// ⚠️ UN `arguments` LIÉ : rendre un indice non inscriptible le DÉLIE (ES5.1
// §10.6, [[DefineOwnProperty]] étape 5.b.ii) après y avoir recopié la valeur de
// la liaison -- sans quoi `Object.freeze(arguments); a = 9; arguments[0]`
// rendrait 9.
Completion figer(Vm& vm, const Value* argv, size_t argc, bool geler, Interrupt& in) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError,
                                          geler ? u"Object.freeze exige un objet" : u"Object.seal exige un objet");
  Obj* x = o.as_obj();
  Heap& h = vm.heap();
  if (x->cell_kind() == CellKind::Arr) {
    Arr* a = static_cast<Arr*>(x);
    if (!a->despecialiser(h, 0)) return native_heap_refusal();   // rien d'écrit : rejoué
  }
  // Plus rien n'alloue. Une Box String : ses indices virtuels sont DÉJÀ non
  // inscriptibles et non configurables ; `length` aussi.
  for (size_t i = 0; i < x->own_count(); ++i) {
    if ((i & 1023) == 0) in.poll();   // ⚠️ on NE s'arrête PAS ici : un effet a pu avoir lieu
    Property* p = x->find_own(x->own_at(i).key);
    uint8_t f = static_cast<uint8_t>(p->flags & ~kConfigurable);
    if (geler && !(p->flags & kAccessor)) f = static_cast<uint8_t>(f & ~kWritable);
    Value v = p->value;
    if (geler && x->cell_kind() == CellKind::Args) {
      if (Property* l = vm.liaison_liee_for_natives(x, p->key)) {
        v = l->value;
        static_cast<Args*>(x)->unmap_key(p->key);
      }
    }
    x->set_own_attributes(p, f, v, p->getter, p->setter);
  }
  if (x->cell_kind() == CellKind::Arr && geler) static_cast<Arr*>(x)->make_length_readonly();
  x->prevent_extensions();
  return native_value(o);
}

// isSealed / isFrozen (ES5.1 §15.2.3.11-.12) : pure lecture -- interrompre
// est permis. Une partie dense non vide est faite de propriétés configurables
// et inscriptibles ; `length` d'un Arr est non configurable, inscriptible
// sauf après le gel ; les virtuelles d'une Box String sont figées.
Completion integrite(Vm& vm, const Value* argv, size_t argc, bool geler, Interrupt& in) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError,
                                          geler ? u"Object.isFrozen exige un objet" : u"Object.isSealed exige un objet");
  const Obj* x = o.as_obj();
  if (x->cell_kind() == CellKind::Arr) {
    const Arr* a = static_cast<const Arr*>(x);
    if (!a->dense().empty()) return native_value(Value::boolean(false));
    if (geler && a->length_writable()) return native_value(Value::boolean(false));
  }
  for (size_t i = 0; i < x->own_count(); ++i) {
    if ((i & 1023) == 0) {
      in.poll();
      if (in.stopped()) return interrompu();
    }
    const Property& p = x->own_at(i);
    if (p.flags & kConfigurable) return native_value(Value::boolean(false));
    if (geler && !(p.flags & kAccessor) && (p.flags & kWritable)) return native_value(Value::boolean(false));
  }
  return native_value(Value::boolean(!x->extensible()));
}

// hasOwnProperty / propertyIsEnumerable (ES5.1 §15.2.4.5, §15.2.4.7). V est
// déjà converti (le répartiteur, étape 1) ; ToObject(this) (étape 2) est fait
// ICI, sans allouer : une primitive chaîne répond pour `length` et ses indices,
// une autre primitive n'a aucune propriété propre.
Completion propre(Vm& vm, const Value& self, const Value* argv, size_t argc, bool enumerable, const char16_t* nom) {
  const Str* cle = (argc > 0 && argv[0].is_string()) ? argv[0].as_str() : vm.atome(Vm::kUndefined);
  if (self.is_nullish())
    return native_throw(vm, ErrorKind::TypeError, std::u16string(nom) + u" : le receveur ne peut pas être null ni undefined");
  const Str* s = nullptr;
  const Obj* x = nullptr;
  if (self.is_string()) s = self.as_str();
  else if (!self.is_object()) return native_value(Value::boolean(false));
  else {
    x = self.as_obj();
    s = chaine_virtuelle(x);
  }
  uint32_t i = 0;
  const bool est_indice = indice(cle, i);
  const bool est_longueur = same_text(cle, vm.atome(Vm::kLength));
  if (s != nullptr) {
    if (est_longueur) return native_value(Value::boolean(!enumerable));
    if (est_indice && i < s->length()) return native_value(Value::boolean(true));
  }
  if (x == nullptr) return native_value(Value::boolean(false));
  if (x->cell_kind() == CellKind::Arr) {
    if (est_longueur) return native_value(Value::boolean(!enumerable));
    if (est_indice && i < static_cast<const Arr*>(x)->dense().size()) return native_value(Value::boolean(true));
  }
  const Property* p = x->find_own(cle);
  if (p == nullptr) return native_value(Value::boolean(false));
  return native_value(Value::boolean(!enumerable || (p->flags & kEnumerable) != 0));
}

}  // namespace

// Object(value) et new Object(value) (ES5.1 §15.2.1.1, §15.2.2.1) : null,
// undefined ou absent -> un objet neuf ; un objet -> lui-même ; une primitive
// -> sa Box (ToObject, sans JavaScript).
Completion nat_object(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value v = argc > 0 ? argv[0] : Value();
  if (v.is_nullish()) {
    PlainObj* o = vm.heap().new_object(vm.intrinsics().object_proto);
    if (o == nullptr) return native_heap_refusal();
    return native_value(Value::object(o));
  }
  if (v.is_object()) return native_value(v);
  Box* b = vm.to_object_for_natives(v);
  if (b == nullptr) return native_heap_refusal();
  return native_value(Value::object(b));
}

// Object.getPrototypeOf(O) (ES5.1 §15.2.3.2) : TypeError si O n'est pas un objet.
Completion nat_object_get_prototype_of(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError, u"Object.getPrototypeOf exige un objet");
  Obj* p = o.as_obj()->prototype();
  return native_value(p == nullptr ? Value::null() : valeur_objet(p));
}

Completion nat_object_get_own_property_names(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return lister(vm, argv, argc, true, in);
}

Completion nat_object_keys(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return lister(vm, argv, argc, false, in);
}

// %OwnEnumerableKeys(o) (12b, l'intrinsèque de defineProperties) : Object.keys, sur
// un objet que l'amorce a déjà passé par %ToObject -- le contrôle de `lister` ne
// tombe jamais. Ici et non dans natives_intrinsics.cpp : elle partage `lister`.
Completion intr_own_enumerable_keys(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return lister(vm, argv, argc, false, in);
}

// Object.preventExtensions(O) (ES5.1 §15.2.3.10) : une écriture, aucune allocation.
Completion nat_object_prevent_extensions(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError, u"Object.preventExtensions exige un objet");
  o.as_obj()->prevent_extensions();
  return native_value(o);
}

Completion nat_object_seal(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return figer(vm, argv, argc, false, in);
}

Completion nat_object_freeze(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return figer(vm, argv, argc, true, in);
}

// Object.isExtensible(O) (ES5.1 §15.2.3.13).
Completion nat_object_is_extensible(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt&) {
  const Value o = argc > 0 ? argv[0] : Value();
  if (!o.is_object()) return native_throw(vm, ErrorKind::TypeError, u"Object.isExtensible exige un objet");
  return native_value(Value::boolean(o.as_obj()->extensible()));
}

Completion nat_object_is_sealed(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return integrite(vm, argv, argc, false, in);
}

Completion nat_object_is_frozen(Vm& vm, const Value&, const Value* argv, size_t argc, Interrupt& in) {
  return integrite(vm, argv, argc, true, in);
}

Completion nat_object_proto_has_own_property(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  return propre(vm, self, argv, argc, false, u"Object.prototype.hasOwnProperty");
}

Completion nat_object_proto_property_is_enumerable(Vm& vm, const Value& self, const Value* argv, size_t argc,
                                                   Interrupt&) {
  return propre(vm, self, argv, argc, true, u"Object.prototype.propertyIsEnumerable");
}

// Object.prototype.isPrototypeOf(V) (ES5.1 §15.2.4.6) : V non objet -> false
// (étape 1) AVANT ToObject(this) (étape 2). Une primitive `this` deviendrait
// une Box NEUVE, qu'aucune chaîne ne peut contenir : faux, sans allouer.
Completion nat_object_proto_is_prototype_of(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  const Value v = argc > 0 ? argv[0] : Value();
  if (!v.is_object()) return native_value(Value::boolean(false));
  if (self.is_nullish())
    return native_throw(vm, ErrorKind::TypeError,
                        u"Object.prototype.isPrototypeOf : le receveur ne peut pas être null ni undefined");
  if (!self.is_object()) return native_value(Value::boolean(false));
  const Obj* o = self.as_obj();
  for (const Obj* p = v.as_obj()->prototype(); p != nullptr; p = p->prototype())
    if (p == o) return native_value(Value::boolean(true));
  return native_value(Value::boolean(false));
}

// Object.prototype.valueOf() (ES5.1 §15.2.4.4) : ToObject(this), converti par
// le répartiteur (receveur Coerce::ToObject).
Completion nat_object_proto_value_of(Vm&, const Value& self, const Value*, size_t, Interrupt&) {
  return native_value(self);
}

// Object.prototype.toString (ES5.1 §15.2.4.2) : « [object » + [[Class]] + « ] ».
// Le `this` BRUT : undefined et null ont leur classe (étapes 1-2).
Completion nat_object_proto_to_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  std::u16string r = u"[object ";
  r += classe_de(self);
  r += u']';
  Str* s = vm.heap().new_string(r);
  if (s == nullptr) return native_heap_refusal();
  return native_value(Value::string(s));
}

}  // namespace sshos::web::js
