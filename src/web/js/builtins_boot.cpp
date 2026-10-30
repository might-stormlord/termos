// src/web/js/builtins_boot.cpp -- LA SOURCE DE L'AMORCE (§12.3). ⚠️ `inline
// constexpr std::u16string_view` : AUCUN constructeur global (le démon lie tout
// src/). ⚠️ L'AMORCE NE LIT AUCUN NOM GLOBAL (Global Constraints) : un script peut
// écraser Object, Math, TypeError ou Function.prototype.call. `undefined` s'écrit
// `void 0`. Une seule IIFE : aucune `var` de tête ne fuit dans le global.
#include "web/js/bootstrap.hpp"

namespace sshos::web::js {
namespace {
inline constexpr std::u16string_view kSourceAmorce = uR"js((function () {
  function estObjet(x) { return (typeof x === 'object' && x !== null) || typeof x === 'function'; }

  // --- les erreurs (ES5.1 §15.11 ; D.2 m23 : Error.prototype.toString lit name et
  // message, qui peuvent être des accesseurs -- donc en JavaScript) ---
  function fabriquer(genre, nom) {
    var E = function (message) {
      var o = %NewError(genre);
      if (message !== void 0) %DefineData(o, 'message', %ToString(message), 5);   // kWritable | kConfigurable
      return o;
    };
    %InstallCtor(nom, E, genre, 1);
  }
  fabriquer(0, 'Error'); fabriquer(1, 'TypeError'); fabriquer(2, 'RangeError');
  fabriquer(3, 'SyntaxError'); fabriquer(4, 'ReferenceError'); fabriquer(5, 'EvalError');
  fabriquer(6, 'URIError');

  %Install('ErrorProto', 'toString', function () {
    var O = this;
    if (!estObjet(O)) %ThrowTypeError('Error.prototype.toString exige un objet');
    var nom = O.name;
    nom = nom === void 0 ? 'Error' : %ToString(nom);
    var msg = O.message;
    msg = msg === void 0 ? '' : %ToString(msg);
    if (nom === '') return msg;
    if (msg === '') return nom;
    return nom + ': ' + msg;
  }, 0);
})();)js";
}  // namespace

Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err) {
  return Compiler::compile(h, kSourceAmorce, CompileMode::Bootstrap, in, err);
}

}  // namespace sshos::web::js
