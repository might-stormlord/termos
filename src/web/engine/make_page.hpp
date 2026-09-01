#pragma once

#include <memory>

#include "web/engine/page.hpp"
#include "web/loader/loader.hpp"
#include "web/url/url.hpp"

namespace sshos::web {

// LE POINT DE BRANCHEMENT DU J2, ET LE SEUL. `apply_response()`
// (web/renderer/renderer.cpp:219-229) construisait TOUJOURS une PlainTextPage
// (l. 224) et IGNORAIT `resp.mime`, qui n'avait AUCUN lecteur dans tout le
// dépôt -- écrit à loader.cpp:229 et :264, lu nulle part. C'est ce
// changement-là, et lui seul, qui donne un appelant de production à TOUT le
// reste du jalon.
//
// ⚠️ LA BASE EST UN ARGUMENT, PAS UN CHAMP DE `Response`. `Response` N'A PAS de
// `final_url` (vérifié, loader.hpp:27-34 : id, ok, mime, charset, body, error),
// et il n'y a aucune redirection au J2. La base vient donc de l'appelant, qui
// la tient déjà : `TabState::current_url` (renderer.hpp:79). Au J5a, quand une
// redirection fera diverger l'URL demandée de l'URL finale, c'est `Response`
// qui gagnera `final_url` et `apply_response()` qui le passera ICI --
// l'argument est déjà en place, et c'est tout l'intérêt de ne pas l'avoir pris
// dans le corps.
//
//   !resp.ok      -> PlainTextPage("Erreur : " + resp.error)
//   « text/html » -> HtmlPage(resp.body, resp.charset, base)
//   tout le reste -> PlainTextPage(resp.body)
//
// Le type de média est comparé SANS SES PARAMÈTRES, SANS CASSE et SANS BLANCS
// DE BORD : load_data_url() met tout l'en-tête dans `mime` (loader.cpp:264),
// donc `data:text/html;charset=utf-8,...` arrive comme « text/html;charset=utf-8 ».
[[nodiscard]] std::unique_ptr<Page> make_page(const Response& resp, const Url& base);

}  // namespace sshos::web
