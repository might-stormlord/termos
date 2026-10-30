// src/web/js/builtins_boot.cpp -- LA SOURCE DE L'AMORCE (§12.3). ⚠️ `inline
// constexpr std::u16string_view` : AUCUN constructeur global (le démon lie tout
// src/). ⚠️ L'AMORCE NE LIT AUCUN NOM GLOBAL (Global Constraints) : un script peut
// écraser Object, Math, TypeError ou Function.prototype.call. `undefined` s'écrit
// `void 0`. Une seule IIFE : aucune `var` de tête ne fuit dans le global.
#include "web/js/bootstrap.hpp"

#include <cassert>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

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
  function definir(O, nom, x) { %DefineOwn(O, nom, x[0], x[1], x[2], x[3], x[4], x[5], x[6], true); }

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

  // --- Array.prototype (12c ; ES5.1 §15.4.4) -- TOUT en JavaScript (R5) : ces
  // méthodes font des [[Get]]/[[Put]] GÉNÉRIQUES (un accesseur d'indice, un
  // mutateur hérité, la `length` d'un objet quelconque exécutent du code). Les
  // %Array…Dense sont des CHEMINS RAPIDES : ils rendent « non éligible » quand le
  // receveur n'est pas un tableau dense simple, et l'algorithme de la norme suit.
  // ⚠️ L'AMORCE NE PASSE JAMAIS PAR Array.prototype : ses listes internes
  // s'écrivent par %DenseAppend (ou dans leur partie dense pré-remplie), ses
  // RÉSULTATS par %CreateDataIndex (§15.4.4 : [[DefineOwnProperty]], jamais
  // [[Put]]), et elle ne lit d'une liste interne que des indices présents.

  // [[Put]](k, v, true) : ES5.1 écrit avec Throw = true dans les intégrées. Le
  // non-strict de la machine IGNORERAIT un refus : on le teste d'abord (%CanPut,
  // pur), puis l'écriture -- qui peut appeler un mutateur. Rien ne tourne entre les deux.
  function ecrire(o, k, v) {
    if (!%CanPut(o, k)) %ThrowTypeError('écriture refusée : ' + %ToString(k));
    o[k] = v;
  }
  function supprimer(o, k) { %DeleteOrThrow(o, k); }
  // Un indice RELATIF (slice, splice : « If relativeStart is negative… ») borné à [0, len].
  function borner(rel, len) { return rel < 0 ? (len + rel > 0 ? len + rel : 0) : (rel < len ? rel : len); }

  // §15.4.4.2
  %Install('ArrayProto', 'toString', function () {
    var array = %ToObject(this), func = array.join;
    if (!%IsCallable(func)) return %ClassString(array);
    return %Call(func, array);
  }, 0);

  // §15.4.4.3 (R = ToString de l'appel : la concaténation de l'étape 10.d).
  %Install('ArrayProto', 'toLocaleString', function () {
    var array = %ToObject(this), len = %ToUint32(array.length), morceaux = [], k, e, o, f;
    for (k = 0; k < len; k++) {
      e = array[k];
      if (e === void 0 || e === null) { %DenseAppend(morceaux, ''); continue; }
      o = %ToObject(e);
      f = o.toLocaleString;
      if (!%IsCallable(f)) %ThrowTypeError('toLocaleString n’est pas une fonction');
      %DenseAppend(morceaux, %ToString(%Call(f, o)));
    }
    return %JoinStrings(morceaux, ',');
  }, 0);

  // §15.4.4.4. La `length` finale est n (celle de node : `[,].concat()` vaut 1).
  %Install('ArrayProto', 'concat', function () {
    var O = %ToObject(this), A = [], n = 0, i = -1, E = O, k, len;
    for (;;) {
      if (%IsArray(E)) {
        len = E.length;                      // la `length` d'un Arr : une donnée, pure
        for (k = 0; k < len; k++, n++) if (k in E) %CreateDataIndex(A, n, E[k]);
      } else {
        %CreateDataIndex(A, n, E);
        n++;
      }
      if (++i >= arguments.length) break;
      E = arguments[i];
    }
    %SetLengthInternal(A, n);
    return A;
  }, 1);

  // §15.4.4.5. ⚠️ JAMAIS `r = r + sep + x` en boucle : chaque concaténation
  // recopie -- cent mille éléments feraient ~5·10⁹ unités copiées. Les morceaux
  // dans une liste, un seul assemblage linéaire (%JoinStrings). `len` (étape 2)
  // est lue AVANT ToString(separator) (étape 4) : le chemin rapide la reçoit.
  %Install('ArrayProto', 'join', function (separator) {
    var O = %ToObject(this), len = %ToUint32(O.length);
    var sep = separator === void 0 ? ',' : %ToString(separator);
    var rapide = %ArrayJoinPrimitives(O, sep, len);
    if (rapide !== void 0) return rapide;
    var morceaux = [];
    for (var i = 0; i < len; i++) {
      var e = O[i];
      %DenseAppend(morceaux, e === void 0 || e === null ? '' : %ToString(e));
    }
    return %JoinStrings(morceaux, sep);
  }, 1);

  // §15.4.4.6
  %Install('ArrayProto', 'pop', function () {
    var O = %ToObject(this), r = %ArrayPopDense(O);
    if (r !== void 0) return r[0];
    var len = %ToUint32(O.length);
    if (len === 0) { ecrire(O, 'length', 0); return void 0; }
    var element = O[len - 1];
    supprimer(O, len - 1);
    ecrire(O, 'length', len - 1);
    return element;
  }, 0);

  // §15.4.4.7
  %Install('ArrayProto', 'push', function () {
    var O = %ToObject(this), n = arguments.length, i;
    if (n === 1 && %ArrayPushDense(O, arguments[0])) return O.length;   // le chemin rapide
    var len = %ToUint32(O.length);
    for (i = 0; i < n; i++) { ecrire(O, len, arguments[i]); len++; }
    ecrire(O, 'length', len);
    return len;
  }, 1);

  // §15.4.4.8 : DANS CET ORDRE, Get(lower), Get(upper), HasProperty(lower), HasProperty(upper).
  %Install('ArrayProto', 'reverse', function () {
    var O = %ToObject(this);
    if (%ArrayReverseDense(O)) return O;
    var len = %ToUint32(O.length), middle = (len - len % 2) / 2, lower, upper, lv, uv, le, ue;
    for (lower = 0; lower !== middle; lower++) {
      upper = len - lower - 1;
      lv = O[lower]; uv = O[upper];
      le = lower in O; ue = upper in O;
      if (le && ue) { ecrire(O, lower, uv); ecrire(O, upper, lv); }
      else if (ue) { ecrire(O, lower, uv); supprimer(O, upper); }
      else if (le) { supprimer(O, lower); ecrire(O, upper, lv); }
    }
    return O;
  }, 0);

  // §15.4.4.9
  %Install('ArrayProto', 'shift', function () {
    var O = %ToObject(this), r = %ArrayShiftDense(O);
    if (r !== void 0) return r[0];
    var len = %ToUint32(O.length), k;
    if (len === 0) { ecrire(O, 'length', 0); return void 0; }
    var first = O[0];
    for (k = 1; k < len; k++) {
      if (k in O) ecrire(O, k - 1, O[k]);
      else supprimer(O, k - 1);
    }
    supprimer(O, len - 1);
    ecrire(O, 'length', len - 1);
    return first;
  }, 0);

  // §15.4.4.10 (et la `length` finale, comme node : `[1, ,].slice(0)` vaut 2).
  %Install('ArrayProto', 'slice', function (start, end) {
    var O = %ToObject(this), len = %ToUint32(O.length);
    var k = borner(%ToInteger(start), len);
    var fin = borner(end === void 0 ? len : %ToInteger(end), len);
    var r = %ArraySliceDense(O, k, fin > k ? fin : k);
    if (r !== void 0) return r;
    var A = [], n = 0;
    for (; k < fin; k++, n++) if (k in O) %CreateDataIndex(A, n, O[k]);
    %SetLengthInternal(A, n);
    return A;
  }, 2);

  // §15.4.4.11 : un TRI FUSION ascendant (stable, O(n log n), aucune récursion),
  // les `undefined` puis les trous À LA FIN (étapes du SortCompare).
  function comparer(x, y, f) {
    if (f !== void 0) { var r = %ToNumber(%Call(f, void 0, x, y)); return r !== r ? 0 : r; }
    var xs = %ToString(x), ys = %ToString(y);
    return xs < ys ? -1 : (xs > ys ? 1 : 0);
  }
  %Install('ArrayProto', 'sort', function (comparefn) {
    var O = %ToObject(this), len = %ToUint32(O.length), i, k;
    if (comparefn !== void 0 && !%IsCallable(comparefn)) %ThrowTypeError('Array.prototype.sort : la comparaison doit être une fonction');
    var vals = [], tmp = [], indefinis = 0;
    for (i = 0; i < len; i++) {
      if (i in O) { var v = O[i]; if (v === void 0) indefinis++; else %DenseAppend(vals, v); }
    }
    var n = vals.length, larg, g, m, d, a, b, j, x;
    for (i = 0; i < n; i++) %DenseAppend(tmp, void 0);
    for (larg = 1; larg < n; larg *= 2) {
      for (g = 0; g < n; g += 2 * larg) {
        m = g + larg < n ? g + larg : n;
        d = g + 2 * larg < n ? g + 2 * larg : n;
        a = g; b = m; j = g;
        while (a < m && b < d) {
          if (comparer(vals[b], vals[a], comparefn) < 0) tmp[j++] = vals[b++];   // strict : STABLE
          else tmp[j++] = vals[a++];
        }
        while (a < m) tmp[j++] = vals[a++];
        while (b < d) tmp[j++] = vals[b++];
      }
      x = vals; vals = tmp; tmp = x;
    }
    for (i = 0; i < n; i++) ecrire(O, i, vals[i]);
    for (k = 0; k < indefinis; k++, i++) ecrire(O, i, void 0);
    for (; i < len; i++) if (i in O) supprimer(O, i);
    return O;
  }, 1);

  // §15.4.4.12. ⚠️ ÉCART À LA LETTRE D'ES5.1, délibéré : `splice(start)` SANS
  // deleteCount retire jusqu'à la fin (ES5.1 ferait ToInteger(undefined) = 0 et
  // ne retirerait rien) -- le comportement de TOUS les navigateurs, qu'ES2015 a
  // écrit ; `splice()` sans argument ne retire rien. La `length` du résultat est
  // actualDeleteCount (node).
  %Install('ArrayProto', 'splice', function (start, deleteCount) {
    var O = %ToObject(this), len = %ToUint32(O.length), argc = arguments.length;
    var debut = borner(%ToInteger(start), len), nb;
    if (argc === 0) nb = 0;
    else if (argc === 1) nb = len - debut;
    else { nb = %ToInteger(deleteCount); nb = nb < 0 ? 0 : (nb < len - debut ? nb : len - debut); }
    var items = [], k, n;
    for (k = 2; k < argc; k++) %DenseAppend(items, arguments[k]);
    var r = %ArraySpliceDense(O, debut, nb, items, len);
    if (r !== void 0) return r;
    var A = [];
    for (k = 0; k < nb; k++) if (debut + k in O) %CreateDataIndex(A, k, O[debut + k]);
    %SetLengthInternal(A, nb);
    n = items.length;
    if (n < nb) {
      for (k = debut; k < len - nb; k++) {
        if (k + nb in O) ecrire(O, k + n, O[k + nb]);
        else supprimer(O, k + n);
      }
      for (k = len; k > len - nb + n; k--) supprimer(O, k - 1);
    } else if (n > nb) {
      for (k = len - nb; k > debut; k--) {
        if (k + nb - 1 in O) ecrire(O, k + n - 1, O[k + nb - 1]);
        else supprimer(O, k + n - 1);
      }
    }
    for (k = 0; k < n; k++) ecrire(O, debut + k, items[k]);
    ecrire(O, 'length', len - nb + n);
    return A;
  }, 2);

  // §15.4.4.13
  %Install('ArrayProto', 'unshift', function () {
    var O = %ToObject(this), argc = arguments.length, items = [], k;
    for (k = 0; k < argc; k++) %DenseAppend(items, arguments[k]);
    if (%ArrayUnshiftDense(O, items)) return O.length;
    var len = %ToUint32(O.length);
    for (k = len; k > 0; k--) {
      if (k - 1 in O) ecrire(O, k + argc - 1, O[k - 1]);
      else supprimer(O, k + argc - 1);
    }
    for (k = 0; k < argc; k++) ecrire(O, k, items[k]);
    ecrire(O, 'length', len + argc);
    return len + argc;
  }, 1);

  // §15.4.4.14-.15 : `len` lue AVANT ToInteger(fromIndex), qui peut exécuter du
  // JavaScript ; le chemin rapide ne cherche pas au-delà.
  %Install('ArrayProto', 'indexOf', function (searchElement) {
    var O = %ToObject(this), len = %ToUint32(O.length), n, k, r;
    if (len === 0) return -1;
    n = arguments.length > 1 ? %ToInteger(arguments[1]) : 0;
    if (n >= len) return -1;
    k = n >= 0 ? n : (len + n > 0 ? len + n : 0);
    r = %ArrayIndexOfDense(O, searchElement, k, 1, len);
    if (r !== -2) return r;
    for (; k < len; k++) if (k in O && O[k] === searchElement) return k;
    return -1;
  }, 1);
  %Install('ArrayProto', 'lastIndexOf', function (searchElement) {
    var O = %ToObject(this), len = %ToUint32(O.length), n, k, r;
    if (len === 0) return -1;
    n = arguments.length > 1 ? %ToInteger(arguments[1]) : len - 1;
    k = n >= 0 ? (n < len - 1 ? n : len - 1) : len + n;
    r = %ArrayIndexOfDense(O, searchElement, k, -1, len);
    if (r !== -2) return r;
    for (; k >= 0; k--) if (k in O && O[k] === searchElement) return k;
    return -1;
  }, 1);

  // §15.4.4.16-.20 : `len` lue, PUIS le contrôle de callbackfn (étapes 2-4) ; les
  // trous sautés ([[HasProperty]] à chaque tour : un rappel qui supprime est vu).
  function rappelable(f, nom) {
    if (!%IsCallable(f)) %ThrowTypeError('Array.prototype.' + nom + ' : le rappel doit être une fonction');
  }
  %Install('ArrayProto', 'every', function (callbackfn, thisArg) {
    var O = %ToObject(this), len = %ToUint32(O.length), k;
    rappelable(callbackfn, 'every');
    for (k = 0; k < len; k++) if (k in O && !%Call(callbackfn, thisArg, O[k], k, O)) return false;
    return true;
  }, 1);
  %Install('ArrayProto', 'some', function (callbackfn, thisArg) {
    var O = %ToObject(this), len = %ToUint32(O.length), k;
    rappelable(callbackfn, 'some');
    for (k = 0; k < len; k++) if (k in O && %Call(callbackfn, thisArg, O[k], k, O)) return true;
    return false;
  }, 1);
  %Install('ArrayProto', 'forEach', function (callbackfn, thisArg) {
    var O = %ToObject(this), len = %ToUint32(O.length), k;
    rappelable(callbackfn, 'forEach');
    for (k = 0; k < len; k++) if (k in O) %Call(callbackfn, thisArg, O[k], k, O);
  }, 1);
  %Install('ArrayProto', 'map', function (callbackfn, thisArg) {
    var O = %ToObject(this), len = %ToUint32(O.length), k, A = [];
    rappelable(callbackfn, 'map');
    %SetLengthInternal(A, len);            // « new Array(len) » (étape 6)
    for (k = 0; k < len; k++) if (k in O) %CreateDataIndex(A, k, %Call(callbackfn, thisArg, O[k], k, O));
    return A;
  }, 1);
  %Install('ArrayProto', 'filter', function (callbackfn, thisArg) {
    var O = %ToObject(this), len = %ToUint32(O.length), k, v, A = [], to = 0;
    rappelable(callbackfn, 'filter');
    for (k = 0; k < len; k++) {
      if (k in O) {
        v = O[k];
        if (%Call(callbackfn, thisArg, v, k, O)) %CreateDataIndex(A, to++, v);
      }
    }
    return A;
  }, 1);

  // §15.4.4.21-.22 : sans valeur initiale, la première case PRÉSENTE ; aucune -> TypeError.
  function reduire(O, callbackfn, argc, initiale, sens, nom) {
    var len = %ToUint32(O.length), k = sens > 0 ? 0 : len - 1, acc, trouve = false;
    rappelable(callbackfn, nom);
    if (argc >= 2) acc = initiale;
    else {
      for (; !trouve && k >= 0 && k < len; k += sens) if (k in O) { acc = O[k]; trouve = true; }
      if (!trouve) %ThrowTypeError('Array.prototype.' + nom + ' : tableau vide sans valeur initiale');
    }
    for (; k >= 0 && k < len; k += sens) if (k in O) acc = %Call(callbackfn, void 0, acc, O[k], k, O);
    return acc;
  }
  %Install('ArrayProto', 'reduce', function (callbackfn, initialValue) {
    return reduire(%ToObject(this), callbackfn, arguments.length, initialValue, 1, 'reduce');
  }, 1);
  %Install('ArrayProto', 'reduceRight', function (callbackfn, initialValue) {
    return reduire(%ToObject(this), callbackfn, arguments.length, initialValue, -1, 'reduceRight');
  }, 1);

  // --- JSON (13 ; ES5.1 §15.12) -- des HABILLAGES : le réviseur, toJSON et le
  // remplaçant sont du JavaScript (§9.5). Le C++ : %JsonParse (la grammaire
  // stricte, itérative) et %JsonQuote (Quote). ⚠️ AUCUN passage par un prototype
  // qu'une page peut écraser : les listes internes par %DenseAppend (ou leur partie
  // dense pré-remplie), l'assemblage par %JoinStrings (jamais `r += …` en boucle :
  // 12c), les clés par %OwnEnumerableKeys. Boolean.prototype.valueOf ORIGINAL,
  // capturé PENDANT l'amorce (avant tout script), comme `appliquer`.
  var valeurBooleenne = true.valueOf;
  // [[DefineOwnProperty]](P, {[[Value]]: v, [[Writable]]: true, [[Enumerable]]: true,
  // [[Configurable]]: true}, jeter) -- 51 : value | writable | enumerable | configurable.
  // Rend faux sur un REJET si `jeter` est faux ; toute autre erreur lève.
  function definirDonnee(O, P, v, jeter) { return %DefineOwn(O, P, 51, v, true, void 0, void 0, true, true, jeter); }
  function contient(liste, x) {
    for (var k = 0; k < liste.length; k++) if (liste[k] === x) return true;
    return false;
  }

  // §15.12.2 Walk. RÉCURSIVE EN JAVASCRIPT : des trames de la MACHINE, jamais la
  // pile C++. La profondeur d'un TEXTE analysé est bornée par kMaxNestingDepth, mais
  // un réviseur peut greffer, sur un frère pas encore marché, une structure plus
  // profonde -- ou cyclique : la borne EFFECTIVE est la pile de la machine (une
  // RangeError nommée, « pile d'exécution épuisée », jamais un plantage).
  // Les clés d'un objet : celles d'Object.keys (étape 3.c.i), lues AVANT la marche.
  function marcher(holder, name, reviver) {
    var val = holder[name], i, len, cles;
    if (estObjet(val)) {
      if (%IsArray(val)) {
        len = val.length;
        for (i = 0; i < len; i++) revoir(val, %ToString(i), reviver);
      } else {
        cles = %OwnEnumerableKeys(val);
        for (i = 0; i < cles.length; i++) revoir(val, cles[i], reviver);
      }
    }
    return %Call(reviver, holder, name, val);
  }
  // Étapes 3.b.iii-iv et 3.c.iii : [[Delete]](P, false) et
  // [[DefineOwnProperty]](P, …, false) -- un REJET est SILENCIEUX (Throw = false) :
  // le `delete` de l'amorce (non stricte) rend faux, %DefineOwn(…, false) aussi ;
  // toute AUTRE erreur sort.
  function revoir(val, P, reviver) {
    var nouveau = marcher(val, P, reviver);
    if (nouveau === void 0) delete val[P];
    else definirDonnee(val, P, nouveau, false);
  }
  %Install('Json', 'parse', function (text, reviver) {
    var j = %JsonParse(%ToString(text)), racine;
    if (!%IsCallable(reviver)) return j;
    racine = {};
    definirDonnee(racine, '', j, true);
    return marcher(racine, '', reviver);
  }, 2);

  // §15.12.3. L'état (stack, indent, gap, PropertyList, ReplacerFunction) est
  // PROPRE À L'APPEL : un toJSON peut rappeler JSON.stringify.
  %Install('Json', 'stringify', function (value, replacer, space) {
    var pile = [], profondeur = 0, retrait = '', ecart = '', liste = void 0, remplacant = void 0;
    var i, len, v, item, classe, enveloppe;

    // DÉTECTION DE CYCLE (étape 1 de JO et JA) : `pile` est la liste `stack`,
    // recherche LINÉAIRE ; ses `profondeur` premières cases sont la pile vivante,
    // le reste une partie dense déjà remplie, réécrite sans [[Put]] hérité.
    function entrer(valeur) {
      for (var k = 0; k < profondeur; k++)
        if (pile[k] === valeur) %ThrowTypeError('JSON.stringify : structure cyclique');
      if (profondeur < pile.length) pile[profondeur] = valeur;
      else %DenseAppend(pile, valeur);
      profondeur++;
    }
    // Str(key, holder).
    function chaineDe(cle, holder) {
      var valeur = holder[cle], toJSON, c;
      if (estObjet(valeur)) {
        toJSON = valeur.toJSON;
        if (%IsCallable(toJSON)) valeur = %Call(toJSON, valeur, cle);
      }
      if (remplacant !== void 0) valeur = %Call(remplacant, holder, cle, valeur);
      if (typeof valeur === 'object' && valeur !== null) {
        c = %ClassString(valeur);
        if (c === '[object Number]') valeur = %ToNumber(valeur);
        else if (c === '[object String]') valeur = %ToString(valeur);
        else if (c === '[object Boolean]') valeur = %Call(valeurBooleenne, valeur);
      }
      if (valeur === null) return 'null';
      if (valeur === true) return 'true';
      if (valeur === false) return 'false';
      if (typeof valeur === 'string') return %JsonQuote(valeur);
      if (typeof valeur === 'number') return valeur - valeur === 0 ? %ToString(valeur) : 'null';   // fini
      if (typeof valeur === 'object') return %IsArray(valeur) ? tableau(valeur) : objet(valeur);
      return void 0;   // undefined, une fonction
    }
    // JO(value).
    function objet(valeur) {
      entrer(valeur);
      var recul = retrait, K = liste !== void 0 ? liste : %OwnEnumerableKeys(valeur), partiel = [], k, s, r;
      retrait += ecart;
      for (k = 0; k < K.length; k++) {
        s = chaineDe(K[k], valeur);
        if (s !== void 0) %DenseAppend(partiel, %JsonQuote(K[k]) + (ecart === '' ? ':' : ': ') + s);
      }
      if (partiel.length === 0) r = '{}';
      else if (ecart === '') r = '{' + %JoinStrings(partiel, ',') + '}';
      else r = '{\n' + retrait + %JoinStrings(partiel, ',\n' + retrait) + '\n' + recul + '}';
      profondeur--;
      retrait = recul;
      return r;
    }
    // JA(value).
    function tableau(valeur) {
      entrer(valeur);
      var recul = retrait, n = valeur.length, partiel = [], k, s, r;
      retrait += ecart;
      for (k = 0; k < n; k++) {
        s = chaineDe(%ToString(k), valeur);
        %DenseAppend(partiel, s === void 0 ? 'null' : s);
      }
      if (partiel.length === 0) r = '[]';
      else if (ecart === '') r = '[' + %JoinStrings(partiel, ',') + ']';
      else r = '[\n' + retrait + %JoinStrings(partiel, ',\n' + retrait) + '\n' + recul + ']';
      profondeur--;
      retrait = recul;
      return r;
    }

    // Étape 4 : le remplaçant, fonction ou liste. Une liste : « each value v of a
    // property of replacer that has an array index property name », en ordre
    // croissant -- PAS « own » : un indice HÉRITÉ compte. Lu par [[Get]] sur
    // 0..length-1 (la forme d'ES2015, celle de node) ; un trou non couvert donne
    // undefined, ignoré.
    if (estObjet(replacer)) {
      if (%IsCallable(replacer)) remplacant = replacer;
      else if (%IsArray(replacer)) {
        liste = [];
        len = replacer.length;
        for (i = 0; i < len; i++) {
          v = replacer[i];
          item = void 0;
          if (typeof v === 'string') item = v;
          else if (typeof v === 'number') item = %ToString(v);
          else if (typeof v === 'object' && v !== null) {
            classe = %ClassString(v);
            if (classe === '[object String]' || classe === '[object Number]') item = %ToString(v);
          }
          if (item !== void 0 && !contient(liste, item)) %DenseAppend(liste, item);
        }
      }
    }
    // Étapes 5-8 : `space`, nombre (borné à 10) ou chaîne (tronquée à 10 unités).
    if (typeof space === 'object' && space !== null) {
      classe = %ClassString(space);
      if (classe === '[object Number]') space = %ToNumber(space);
      else if (classe === '[object String]') space = %ToString(space);
    }
    if (typeof space === 'number') {
      space = %ToInteger(space);
      if (space > 10) space = 10;
      if (space >= 1) ecart = %StringSlice('          ', 0, space);
    } else if (typeof space === 'string') {
      ecart = %StringSlice(space, 0, 10);
    }
    // Étapes 9-11 : l'enveloppe { "": value }.
    enveloppe = {};
    definirDonnee(enveloppe, '', value, true);
    return chaineDe('', enveloppe);
  }, 3);
})();)js";

// L'IMAGE D'AMORCE (12a, étape 8 ; déclenchée en 12c : la compilation de la
// source dépassait 2 ms en Release). La source se compile UNE fois par processus,
// dans un tas temporaire, et le résultat est recopié HORS du tas : du code, des
// nombres, des textes. Chaque Vm SCELLE ensuite l'image dans son propre tas
// (seal_bootstrap) : internement des noms, chaînes de contenu, new_chunk.
// ⚠️ SANS Interrupt : la compilation de l'image ne s'arrête pas -- une fois par
// processus, ~5 ms en Release, 0,2-0,3 s en Debug ASan (mesurés en 12c). Le premier
// Vm(h) (en phase C : le premier WindowHeap) la paie sans pouvoir l'interrompre :
// exception à inscrire au §15.2 (tâche 17b).
BootstrapImage produire_image(std::u16string_view source) {
  BootstrapImage img;
  Heap h;
  Interrupt in;   // sans source : rien ne l'arrête
  Chunk* c = Compiler::compile(h, source, CompileMode::Bootstrap, in, img.erreur);
  if (c == nullptr) return img;   // un DÉFAUT DE CONSTRUCTION : chaque Vm fera naufrage
  img.code = c->code;
  img.constantes.reserve(c->constantes.size());
  for (const Value& v : c->constantes) {
    if (v.is_number()) {
      img.constantes.push_back({v.as_number(), false});
    } else {
      assert(v.is_string() && "une constante d'amorce est un nombre ou une chaîne");
      img.constantes.push_back({std::u16string(v.as_str()->view()), v.as_str()->interned()});
    }
  }
  const auto texte = [](const Str* s) {
    assert(s->interned() && "un nom de gabarit est interné");
    return std::u16string(s->view());
  };
  img.gabarits.reserve(c->gabarits.size());
  for (const FunctionTemplate& g : c->gabarits) {
    BootstrapImage::Gabarit x;
    x.entree = g.entree;
    if (g.nom != nullptr) x.nom = texte(g.nom);
    for (const Str* p : g.parametres) x.parametres.push_back(texte(p));
    for (const Str* v : g.vars) x.vars.push_back(texte(v));
    x.fonctions = g.fonctions;
    x.flags = g.flags;
    x.ligne = g.ligne;
    img.gabarits.push_back(std::move(x));
  }
  // ⚠️ UN CHAMP NEUF de FunctionTemplate ou de Chunk doit être recopié ici ET
  // scellé dans seal_bootstrap. Ces tailles ne le rappellent QUE pour un champ qui
  // fait grossir la structure (Linux x86-64 et aarch64 LP64) : un petit champ
  // (uint8_t, bool) logé dans le remplissage passe sans bruit (ronde 2, N2). Le
  // garde des champs CONNUS est le cas web_js_two_heaps_seal_the_same_bootstrap_image
  // (ecart_de_chunks, contre la compilation directe) -- à étendre avec le champ.
  static_assert(sizeof(FunctionTemplate) == 96, "un champ neuf de FunctionTemplate : produire_image et seal_bootstrap");
  static_assert(sizeof(Chunk) - sizeof(Cell) == 152, "un champ neuf de Chunk : produire_image et seal_bootstrap");
  img.lignes = c->lignes;
  img.noms_appeles = c->noms_appeles;
  img.motifs.reserve(c->motifs.size());
  for (const auto& m : c->motifs) img.motifs.push_back(*m);   // RegexProgram : des vecteurs et un texte, copiable
  img.valide = true;
  return img;
}

}  // namespace

namespace {
Chunk* sceller(Heap& h, const BootstrapImage& image) {
  std::vector<Value> constantes;
  constantes.reserve(image.constantes.size());
  for (const BootstrapImage::Constante& k : image.constantes) {
    if (const double* d = std::get_if<double>(&k.valeur)) {
      constantes.push_back(Value::number(*d));
      continue;
    }
    const std::u16string& t = std::get<std::u16string>(k.valeur);
    Str* x = k.nom ? h.intern(t) : h.new_string(t);
    if (x == nullptr) return nullptr;
    constantes.push_back(Value::string(x));
  }
  std::vector<FunctionTemplate> gabarits;
  gabarits.reserve(image.gabarits.size());
  for (const BootstrapImage::Gabarit& g : image.gabarits) {
    FunctionTemplate x;
    x.entree = g.entree;
    if (g.nom.has_value() && (x.nom = h.intern(*g.nom)) == nullptr) return nullptr;
    for (const std::u16string& p : g.parametres) {
      Str* n = h.intern(p);
      if (n == nullptr) return nullptr;
      x.parametres.push_back(n);
    }
    for (const std::u16string& v : g.vars) {
      Str* n = h.intern(v);
      if (n == nullptr) return nullptr;
      x.vars.push_back(n);
    }
    x.fonctions = g.fonctions;
    x.flags = g.flags;
    x.ligne = g.ligne;
    gabarits.push_back(std::move(x));
  }
  std::vector<std::unique_ptr<RegexProgram>> motifs;
  motifs.reserve(image.motifs.size());
  for (const RegexProgram& m : image.motifs) motifs.push_back(std::make_unique<RegexProgram>(m));
  return h.new_chunk(image.code, std::move(constantes), std::move(gabarits), image.lignes, image.noms_appeles,
                     std::move(motifs));
}

}  // namespace

const BootstrapImage& bootstrap_image() {
  static const BootstrapImage image = produire_image(kSourceAmorce);
  return image;
}

BootstrapImage bootstrap_image_from_source_for_tests(std::u16string_view source) { return produire_image(source); }

std::u16string_view bootstrap_source_for_tests() { return kSourceAmorce; }

Chunk* seal_bootstrap(Heap& h, const BootstrapImage& image, CompileError* err) {
  if (err != nullptr) *err = CompileError{};
  if (!image.valide) {
    if (err != nullptr) *err = image.erreur;
    return nullptr;
  }
  Chunk* c = sceller(h, image);
  if (c == nullptr && err != nullptr) {
    err->message = u"amorce : le tas est plein au scellement";
    err->heap = true;
  }
  return c;
}

Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err) {
  (void)in;   // l'image se compile une fois, sans source d'arrêt : exception à inscrire au §15.2 (tâche 17b)
  return seal_bootstrap(h, bootstrap_image(), &err);
}

}  // namespace sshos::web::js
