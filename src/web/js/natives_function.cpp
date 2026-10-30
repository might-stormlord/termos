// src/web/js/natives_function.cpp -- LES NATIFS DE Function (ES5.1 §15.3).
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : il ne reçoit que des
// valeurs converties par le répartiteur.
#include "web/js/native.hpp"

#include <string>
#include <vector>

#include "web/js/vm.hpp"

namespace sshos::web::js {

// Function.prototype LUI-MÊME (ES5.1 §15.3.4) : « itself a Function object …
// that, when invoked, accepts any arguments and returns undefined ». Pas de
// [[Construct]] (la ligne de kNatives n'en a pas).
Completion nat_function_prototype(Vm&, const Value&, const Value*, size_t, Interrupt&) {
  return native_value(Value::undefined());
}

// Function.prototype.bind (ES5.1 §15.3.4.5). Le receveur est une fonction
// (Verif::Fonction). ⚠️ APLATI : lier une Bound lie SA cible, avec SON `this`
// et SES arguments suivis des nouveaux -- ce que la composition de deux
// [[Call]] de §15.3.4.5.1 produit, en un seul dépliage (object.hpp).
// `length` (étapes 15-17) : max(0, length de la cible - nombre d'arguments
// liés ici), la cible étant le RECEVEUR (une Bound a déjà la sienne réduite) ;
// lue comme propriété PROPRE de DONNÉES -- non configurable sur toute fonction
// (§12.9) : jamais un accesseur. Pas de `prototype` (la NOTE de §15.3.4.5 :
// « do not have a prototype property »). ⚠️ Les accesseurs empoisonnés `caller`
// et `arguments` (étapes 20-21) ne sont PAS posés : c'est du mode strict, que
// le moteur n'a pas (§5.3, §20 de la spec).
Completion nat_function_proto_bind(Vm& vm, const Value& self, const Value* argv, size_t argc, Interrupt&) {
  Fun* recu = static_cast<Fun*>(self.as_obj());
  const Value this_lie = argc > 0 ? argv[0] : Value::undefined();
  const size_t nouveaux = argc > 0 ? argc - 1 : 0;
  double longueur = 0;
  if (const Property* p = recu->find_own(vm.atome(Vm::kLength));
      p != nullptr && !(p->flags & kAccessor) && p->value.is_number())
    longueur = p->value.as_number() - static_cast<double>(nouveaux);
  if (!(longueur > 0)) longueur = 0;
  Fun* cible = recu;
  Value this_final = this_lie;
  std::vector<Value> lies;   // TEMPORAIRE de l'appel : new_bound recopie et charge
  if (recu->form() == FunForm::Bound) {
    cible = recu->bound_target();
    this_final = recu->bound_this();
    lies = recu->bound_args();
  }
  for (size_t i = 0; i < nouveaux; ++i) lies.push_back(argv[1 + i]);
  Heap& h = vm.heap();
  Fun* f = h.new_bound(vm.intrinsics().function_proto, cible, this_final, lies.data(), lies.size());
  if (f == nullptr || !f->add_own(h, vm.atome(Vm::kLength), Value::number(longueur), 0))
    return native_heap_refusal();
  return native_value(Value::function(f));
}

// Function.prototype.toString (ES5.1 §15.3.4.2 : « implementation-dependent »).
// Le source n'est pas conservé (§20.2 de la spec) : un TEXTE DE REMPLACEMENT.
// Une fonction de script rend `function NOM() { [code source non conservé] }` ;
// un natif, une intrinsèque ou une liée, `function NOM() { [native code] }` --
// l'idiome `/\[native code\]/.test(f)` des bibliothèques détecte ainsi les
// intégrées, et pas les fonctions de script.
Completion nat_function_proto_to_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  const Fun* f = static_cast<const Fun*>(self.as_obj());
  std::u16string nom;
  bool natif = true;
  switch (f->form()) {
    case FunForm::Script: {
      const Str* n = f->chunk()->gabarits[f->gabarit()].nom;
      if (n != nullptr) nom = std::u16string(n->view());
      natif = false;
      break;
    }
    case FunForm::Native: nom = std::u16string(kNatives[f->native_index()].nom); break;
    case FunForm::Intrinsic:
      switch (f->intrinsic()) {
        case IntrinsicId::Eval: nom = u"eval"; break;
        case IntrinsicId::Function: nom = u"Function"; break;
        case IntrinsicId::Call: nom = u"call"; break;
        case IntrinsicId::Apply: nom = u"apply"; break;
        case IntrinsicId::kCount: break;
      }
      break;
    case FunForm::Bound: break;   // anonyme (ES5.1 ne la nomme pas)
  }
  const std::u16string texte =
      u"function " + nom + (natif ? u"() { [native code] }" : u"() { [code source non conservé] }");
  Str* s = vm.heap().new_string(texte);
  if (s == nullptr) return native_heap_refusal();
  return native_value(Value::string(s));
}

}  // namespace sshos::web::js
