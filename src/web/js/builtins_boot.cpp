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

  // --- RegExp (satellite R4b ; ES5.1 §15.10.3-.4, §15.10.6.2-.3) ---------------
  // §15.10.4.1 : un motif RegExp ET des drapeaux -> TypeError ; sinon P PUIS F,
  // undefined -> '' (PAS 'undefined'). source, global… d'une RegExp sont des
  // données NON CONFIGURABLES et NON INSCRIPTIBLES (§15.10.7) : les lire ici ne
  // peut exécuter aucun JavaScript.
  function regexpDepuis(pattern, flags) {
    var P, F;
    if (%IsRegExp(pattern)) {
      if (flags !== void 0) %ThrowTypeError('new RegExp : un motif RegExp n’accepte pas de drapeaux');
      P = pattern.source;
      F = (pattern.global ? 'g' : '') + (pattern.ignoreCase ? 'i' : '') + (pattern.multiline ? 'm' : '');
    } else {
      P = pattern === void 0 ? '' : %ToString(pattern);
      F = flags === void 0 ? '' : %ToString(flags);
    }
    return %RegexCreate(P, F);
  }
  // §15.10.3.1 : APPELÉ (pas par new) sur une RegExp sans drapeaux, il la rend ELLE-MÊME.
  %InstallRegExp(function (pattern, flags) {
    if (!%IsConstructCall() && %IsRegExp(pattern) && flags === void 0) return pattern;
    return regexpDepuis(pattern, flags);
  });
  // §15.10.6.2, DANS CET ORDRE : R (étape 1, TypeError), ToString(string) (étape
  // 2), ToInteger(lastIndex) (étapes 4-5) -- qui exécute du JavaScript si
  // lastIndex VAUT un objet (il est inscriptible : décision n° 1). Le C++ fait le
  // reste. ⚠️ C'EST CETTE FONCTION, jamais la propriété `exec`, que match et
  // replace appellent (R5 : « the standard built-in function »).
  function exec(R, string, mode) {
    if (!%IsRegExp(R)) %ThrowTypeError(mode ? 'RegExp.prototype.test exige une expression régulière'
                                            : 'RegExp.prototype.exec exige une expression régulière');
    var S = %ToString(string);
    return %RegexExecRaw(R, S, %ToInteger(R.lastIndex), mode);
  }
  %Install('RegExpProto', 'exec', function (string) { return exec(this, string, 0); }, 1);
  %Install('RegExpProto', 'test', function (string) { return exec(this, string, 1); }, 1);

  // --- les descripteurs (12b, §12.1 : defineProperty, defineProperties et create
  // LISENT un objet descripteur dont les champs peuvent être des accesseurs ;
  // %DefineOwn ne reçoit qu'un descripteur DÉJÀ LU en entier) ---

  // ToPropertyDescriptor (ES5.1 §8.10.5) -- l'ORDRE est celui de la norme :
  // enumerable, configurable, value, writable, get, set ; chacun HasProperty puis Get.
  function lireDescripteur(d) {
    if (!estObjet(d)) %ThrowTypeError('un descripteur de propriété doit être un objet');
    var champs = 0, enumerable = false, configurable = false, valeur = void 0, ecrivable = false;
    var getter = void 0, setter = void 0;
    if ('enumerable' in d) { champs |= 16; enumerable = !!d.enumerable; }
    if ('configurable' in d) { champs |= 32; configurable = !!d.configurable; }
    if ('value' in d) { champs |= 1; valeur = d.value; }
    if ('writable' in d) { champs |= 2; ecrivable = !!d.writable; }
    if ('get' in d) {
      champs |= 4; getter = d.get;
      if (getter !== void 0 && !%IsCallable(getter)) %ThrowTypeError('`get` doit être une fonction');
    }
    if ('set' in d) {
      champs |= 8; setter = d.set;
      if (setter !== void 0 && !%IsCallable(setter)) %ThrowTypeError('`set` doit être une fonction');
    }
    if ((champs & 12) && (champs & 3)) %ThrowTypeError('un descripteur ne peut pas être à la fois de données et d’accesseur');
    return [champs, valeur, ecrivable, getter, setter, enumerable, configurable];
  }
  function definir(O, nom, x) { %DefineOwn(O, nom, x[0], x[1], x[2], x[3], x[4], x[5], x[6]); }

  %Install('ObjectCtor', 'defineProperty', function (O, P, Attributes) {
    if (!estObjet(O)) %ThrowTypeError('Object.defineProperty exige un objet');
    var nom = %ToString(P);                      // §15.2.3.6 étape 2, AVANT le descripteur
    definir(O, nom, lireDescripteur(Attributes));
    return O;
  }, 3);

  // §15.2.3.7 : TOUS les descripteurs lus (étape 5), PUIS tous définis (étape 6).
  function definirPlusieurs(O, Properties) {
    if (!estObjet(O)) %ThrowTypeError('Object.defineProperties exige un objet');
    var props = %ToObject(Properties);
    var noms = %OwnEnumerableKeys(props), lus = [], i;
    for (i = 0; i < noms.length; i++) %DenseAppend(lus, lireDescripteur(props[noms[i]]));
    for (i = 0; i < noms.length; i++) definir(O, noms[i], lus[i]);
    return O;
  }
  %Install('ObjectCtor', 'defineProperties', definirPlusieurs, 2);

  %Install('ObjectCtor', 'create', function (O, Properties) {
    if (!estObjet(O) && O !== null) %ThrowTypeError('Object.create exige un objet ou null');
    var obj = %ObjectCreate(O);
    if (Properties !== void 0) definirPlusieurs(obj, Properties);
    return obj;
  }, 2);

  // §15.2.3.3 : le TYPE de O (étape 1) AVANT ToString(P) (étape 2) -- d'où
  // l'habillage (décision contestée n° 2 b).
  %Install('ObjectCtor', 'getOwnPropertyDescriptor', function (O, P) {
    if (!estObjet(O)) %ThrowTypeError('Object.getOwnPropertyDescriptor exige un objet');
    return %GetOwnPropDesc(O, %ToString(P));
  }, 2);

  // §15.2.4.3
  %Install('ObjectProto', 'toLocaleString', function () {
    var O = %ToObject(this), f = O.toString;
    if (!%IsCallable(f)) %ThrowTypeError('toString n’est pas une fonction');
    return %Call(f, O);
  }, 0);

  // L'aide d'`apply` (11d) : CreateListFromArrayLike, en JS parce que `length` et
  // les indices peuvent être des accesseurs (§12.1, ligne `apply`). ⚠️ 16384 est
  // Vm::kMaxArgumentsApply (vm.hpp, static_assert) : la borne du chemin en données,
  // vérifiée AVANT de lire le moindre indice, comme lui.
  %RegisterHelper('ArrayLikeToDense', function (o) {
    var n = %ToUint32(o.length), a = [];
    if (n > 16384) %ThrowRangeError('Function.prototype.apply : trop d’arguments');
    for (var i = 0; i < n; i++) %DenseAppend(a, o[i]);
    return a;
  });

  // --- les formes à motif (satellite R5 ; ES5.1 §15.5.4.10-.12, .14) -----------
  // L'apply ORIGINAL, capturé PENDANT l'amorce (avant tout script) sur une fonction
  // de l'amorce elle-même : aucun nom global lu, et un script qui écrase
  // Function.prototype.apply ne change rien ici (Vm::construire pose `apply` AVANT
  // d'exécuter l'amorce). %Call(appliquer, f, t, args) = f.apply(t, args).
  var appliquer = estObjet.apply;
  function motifDe(regexp) { return %IsRegExp(regexp) ? regexp : regexpDepuis(regexp, void 0); }
  // §15.5.4.10 étape 8 : lastIndex à 0, puis l'exec STANDARD jusqu'à null ; un
  // appariement VIDE avance lastIndex d'une unité (sinon : boucle sans fin).
  // ⚠️ ÉCART À LA LETTRE D'ES5.1, délibéré (R5) : l'étape 8.f compare lastIndex à
  // previousLastIndex, et un vide qui suit un saut (/^/gm sur "a\nb" : vide en 0,
  // puis en 2) est alors rendu DEUX fois -- ">a\n>>b". Le défaut est corrigé par
  // ES2015 (« If matchStr is the empty String ») et aucun moteur ne l'a eu : on
  // avance sur TOUT appariement vide. lastIndex vaut ici la fin de r (exec global).
  function tousLesResultats(rx, S) {
    %SetLastIndex(rx, 0);
    var tous = [], r;
    for (;;) {
      r = exec(rx, S, 0);
      if (r === null) return tous;
      if (r[0] === '') %SetLastIndex(rx, rx.lastIndex + 1);
      %DenseAppend(tous, r);
    }
  }
  %Install('StringProto', 'match', function (regexp) {
    var S = %ToString(%CheckCoercible(this));
    var rx = motifDe(regexp);
    if (!rx.global) return exec(rx, S, 0);
    var tous = tousLesResultats(rx, S), A = [], i;
    if (tous.length === 0) return null;
    for (i = 0; i < tous.length; i++) %DenseAppend(A, tous[i][0]);
    return A;
  }, 1);
  // §15.5.4.12 : lastIndex et global IGNORÉS, lastIndex INCHANGÉ.
  %Install('StringProto', 'search', function (regexp) {
    var S = %ToString(%CheckCoercible(this));
    var r = %RegexSearch(motifDe(regexp), S, 0, S.length);
    return r === null ? -1 : r[0];
  }, 1);
  // §15.5.4.11. ⚠️ TOUS les appariements D'ABORD (« in the same manner as in
  // String.prototype.match »), PUIS les remplacements : une fonction de
  // remplacement qui touche lastIndex ne change PAS la liste (Review Focus n° 7).
  // Forme à CHAÎNE (12b) : la PREMIÈRE occurrence ; la fonction reçoit (trouvé, position, S).
  %Install('StringProto', 'replace', function (searchValue, replaceValue) {
    var S = %ToString(%CheckCoercible(this));
    var motif = %IsRegExp(searchValue);
    var cherche = motif ? searchValue : %ToString(searchValue);
    var fonction = %IsCallable(replaceValue);
    var rep = fonction ? replaceValue : %ToString(replaceValue);
    var tous = [], r, pos, k, j, m, position, captures, args, out = '', fin = 0, rempl;
    if (!motif) {
      pos = %StringIndexOf(S, cherche, 0);
      if (pos < 0) return S;
      r = fonction ? %ToString(%Call(rep, void 0, cherche, pos, S)) : %ExpandReplacement(rep, cherche, pos, S, void 0);
      return %StringSlice(S, 0, pos) + r + %StringSlice(S, pos + cherche.length, S.length);
    }
    if (cherche.global) tous = tousLesResultats(cherche, S);
    else { r = exec(cherche, S, 0); if (r !== null) %DenseAppend(tous, r); }
    for (k = 0; k < tous.length; k++) {
      r = tous[k]; m = r[0]; position = r.index; captures = [];
      for (j = 1; j < r.length; j++) %DenseAppend(captures, r[j]);
      if (fonction) {
        args = [m];
        for (j = 0; j < captures.length; j++) %DenseAppend(args, captures[j]);
        %DenseAppend(args, position);
        %DenseAppend(args, S);
        rempl = %ToString(%Call(appliquer, rep, void 0, args));
      } else {
        rempl = %ExpandReplacement(rep, m, position, S, captures);
      }
      out += %StringSlice(S, fin, position) + rempl;
      fin = position + m.length;
    }
    return out + %StringSlice(S, fin, S.length);
  }, 2);
  // §15.5.4.14 : limit (étape 5) AVANT separator (étape 8) -- d'où l'habillage
  // (décision contestée n° 2 c) -- et une RegExp n'est PAS convertie.
  %Install('StringProto', 'split', function (separator, limit) {
    var S = %ToString(%CheckCoercible(this));
    var lim = limit === void 0 ? 4294967295 : %ToUint32(limit);
    var motif = %IsRegExp(separator);
    var R = motif ? separator : (separator === void 0 ? void 0 : %ToString(separator));
    if (lim === 0) return [];
    if (separator === void 0) return [S];
    return motif ? separerParMotif(S, R, lim) : %SplitString(S, R, lim);
  }, 2);
  // Étapes 10-16 pour un motif. SplitMatch est [[Match]] ANCRÉ en q -- lastIndex et
  // global ignorés. %RegexSearch(R, S, q, s - 1) rend le premier q' >= q où il
  // réussit : les q intermédiaires sont les « z is failure, q = q + 1 » de la norme,
  // et « q ≠ s » exclut l'essai en s (d'où s - 1).
  function separerParMotif(S, R, lim) {
    var A = [], s = S.length, p = 0, q = 0, z, e, i;
    if (s === 0) return %RegexSearch(R, S, 0, 0) === null ? [S] : A;
    while (q < s) {
      z = %RegexSearch(R, S, q, s - 1);
      if (z === null) break;
      e = z[1];
      if (e === p) { q = z[0] + 1; continue; }         // vide à la fin du morceau précédent
      %DenseAppend(A, %StringSlice(S, p, z[0]));
      if (A.length === lim) return A;
      for (i = 2; i < z.length; i++) {                 // les captures, undefined COMPRIS
        %DenseAppend(A, z[i]);
        if (A.length === lim) return A;
      }
      p = e;
      q = p;
    }
    %DenseAppend(A, %StringSlice(S, p, s));
    return A;
  }
})();)js";
}  // namespace

Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err) {
  return Compiler::compile(h, kSourceAmorce, CompileMode::Bootstrap, in, err);
}

}  // namespace sshos::web::js
