#pragma once

namespace sshos {

// LE GARDE PERMANENT DU PROJET, en six lignes.
//
// Combine plusieurs lambdas en un objet appelable unique, à donner à
// std::visit. Sans `default` ni surcharge générique `auto&&`, l'ensemble doit
// couvrir CHAQUE alternative du variant, sans quoi la résolution échoue -- à
// la COMPILATION, sur toutes les machines, en nommant le type oublié.
//
// C'est ce qui ferme la famille de défaut la plus coûteuse de ce projet : du
// code branché nulle part (§9 bis de docs/REPRISE.md, vingt-quatre fois).
// Session::on_input a été le premier appelant ; le lien du moteur web est le
// deuxième et le troisième.
//
// NE JAMAIS ajouter de `default`, de `auto&&` fourre-tout ni de surcharge
// générique dans un visit qui s'en sert : chacun de ces trois gestes rend le
// silence à la porte d'entrée.
template <class... Ts>
struct overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
overloaded(Ts...) -> overloaded<Ts...>;

}  // namespace sshos
