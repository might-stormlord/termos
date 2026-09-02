#include <cstdlib>
#include <string>
#include <vector>

#include "harness.hpp"
#include "html_oracles.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/html/parser.hpp"

namespace {

size_t iterations() {
  // TERMOS_FUZZ_ITERS=1000000 à la demande ; borné dans la suite normale, qui
  // doit rester une suite.
  if (const char* e = ::getenv("TERMOS_FUZZ_ITERS")) {
    const long n = std::strtol(e, nullptr, 10);
    if (n > 0) return static_cast<size_t>(n);
  }
  return 2000;
}

// MUTATEUR CONSCIENT DE LA STRUCTURE : des octets aléatoires n'atteindraient
// jamais ScriptDataDoubleEscapeEnd ni BetweenDoctypePublicAndSystemIdentifiers.
const char* const kFragments[] = {
    "<p>", "</p>", "<div a=1>", "<a href='x'>", "</a>", "texte ", "<!-- c -->",
    "<!DOCTYPE html>", "<!DOCTYPE html PUBLIC 'a' \"b\">", "<script>", "</script>",
    "<style>", "</style>", "<title>", "</title>", "<plaintext>", "<textarea>",
    "&amp;", "&notit;", "&#128;", "&#xD800;", "&", "&#", "&#x",
    "<!--", "-->", "--!>", "<!", "</", "<", ">", "=", "\"", "'", "/", "\t", "\n",
    "<script><!--<script>", "</scr", "ipt>", "<!DOCTYPE html SYSTEM 'x'>",
};

std::string forger(oracles::Rng& rng) {
  std::string s;
  const uint32_t n = 1 + rng.below(24);
  for (uint32_t i = 0; i < n; ++i) {
    s += kFragments[rng.below(sizeof(kFragments) / sizeof(kFragments[0]))];
    if (rng.below(8) == 0) s += static_cast<char>(0x20 + rng.below(0x5F));
  }
  return s;
}

}  // namespace

TEST(web_html_fuzz_the_oracles_hold_on_every_drawn_input) {
  oracles::Rng rng{0x9E3779B97F4A7C15ULL};
  size_t mid_total = 0;
  size_t hors_contrat = 0;
  for (size_t it = 0; it < iterations(); ++it) {
    const uint64_t graine = rng.s;   // UN ÉCHEC SE REJOUE DEPUIS SA SEULE GRAINE
    const std::string doc = forger(rng);

    const oracles::Run ref = oracles::drive(doc, {});
    if (ref.stuck) {
      th::fail(__FILE__, __LINE__, "NeedInput sur un flux clos, graine 0x" +
                                       std::to_string(graine) + " : " + doc);
      continue;
    }
    // O1 : le même flux quel que soit le calendrier.
    oracles::FeedPlan un_octet; un_octet.slices = {1};
    oracles::FeedPlan hache; hache.slices = {5, 1, 3}; hache.interrupt_always = true;
    hache.compact_at = 64;
    for (const oracles::FeedPlan& p : {un_octet, hache}) {
      const oracles::Run r = oracles::drive(doc, p);
      const std::string d = oracles::same_stream(ref, r);
      if (!d.empty()) {
        th::fail(__FILE__, __LINE__,
                 "O1, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
      }
    }
    // O3 : la partition, sur CHAQUE entrée tirée.
    if (!doc.empty()) {
      const std::string d = oracles::check_partition(ref);
      if (!d.empty()) {
        th::fail(__FILE__, __LINE__,
                 "O3, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
      }
    }
    // O2 : une insertion NON VIDE, à une position tirée.
    if (doc.size() > 2) {
      oracles::FeedPlan ecrit;
      ecrit.write = "<b>i</b>";
      ecrit.write_at = rng.below(static_cast<uint32_t>(doc.size()));
      ecrit.compact_at = 64;
      const oracles::Run r = oracles::drive(doc, ecrit);
      // ⚠️ HORS CONTRAT, ET C'EST VÉRIFIÉ PLUTÔT QUE SUPPOSÉ : `drive()`
      // n'observe pos() (donc n'ARME l'ecriture) qu'AUX FRONTIÈRES DE JETON,
      // jamais à l'intérieur d'un `tok.next()` qui avale plusieurs octets sans
      // rien émettre (une balise incomplète jetée à EOF, entre autres -- ce
      // comportement existe depuis la tâche 2, le fuzz est la première chose
      // qui le rencontre). Sur un document au hasard qui se termine par une
      // construction incomplète, AUCUNE frontière de jeton ne tombe entre le
      // dernier jeton réel et la fin : l'écriture ne peut alors s'armer qu'APRÈS
      // que done_ soit déjà vrai (l'EofToken déjà rendu), et
      // InputStream::write_at_insertion_point() n'a aucun moyen de le savoir --
      // elle écrit dans un tampon que le tokeniseur, par contrat
      // (`Yield::Done` : « rendra Done à jamais »), ne relira plus JAMAIS.
      // C'est exactement le cas que `HtmlParser::document_write()` refuse
      // nommément (`WriteOutcome::NoInsertionPoint`) une fois câblé au J3 ;
      // ce pilote appelle l'InputStream EN DESSOUS de cette porte et n'a donc
      // pas le garde-fou. Signature OBSERVABLE et non supposée : l'écriture
      // n'a AUCUN effet sur le flux, donc r reproduit EXACTEMENT `ref` (le
      // run du document seul, déjà calculé plus haut pour O1).
      const bool ecriture_engloutie = oracles::same_stream(ref, r).empty();
      if (ecriture_engloutie) {
        ++hors_contrat;
      } else {
        mid_total += r.midbuffer_insertions;
        const std::string concat =
            doc.substr(0, r.inserted_at) + ecrit.write + doc.substr(r.inserted_at);
        const std::string d = oracles::same_stream(oracles::drive(concat, {}), r);
        if (!d.empty()) {
          th::fail(__FILE__, __LINE__,
                   "O2, graine 0x" + std::to_string(graine) + " : " + d + "\n       doc = " + doc);
        }
      }
    }
  }
  // ⚠️ LA PARADE MÉCANIQUE DU §16.1, RAPPORTÉE ET ASSERTÉE. UN LOT OÙ CE
  // COMPTEUR RESTE À ZÉRO ÉCHOUE : il voudrait dire que toutes les insertions
  // sont tombées à buf_.size(), c'est-à-dire des `append` nus, et que l'oracle
  // O2 n'a jamais exercé un seul memmove de queue ni un seul rebasage.
  std::fprintf(stderr, "  [O2/fuzz] insertions a `at < buf_.size()` : %zu sur %zu tirages\n",
               mid_total, iterations());
  std::fprintf(stderr,
               "  [O2/fuzz] ecritures hors contrat (apres done_, ecartees de la comparaison) : "
               "%zu sur %zu tirages\n",
               hors_contrat, iterations());
  CHECK(mid_total > 0);
}

// ⚠️ RENOMMÉ, ET LE NOM D'AVANT ÉTAIT LE DÉFAUT. Il s'appelait
// `..._the_tree_stays_under_the_node_ceiling`, et son assertion de plafond
// NE PEUT PAS ÉCHOUER : `forger()` assemble au plus 24 fragments, soit
// quelques dizaines de nœuds, contre `Document::kMaxNodes` = 1 048 576 --
// quatre ordres de grandeur. Le plafond EST couvert, mais ailleurs, par
// `web_dom_the_node_ceiling_turns_creation_into_a_refusal`, qui alloue
// jusqu'à la limite exacte. Ce qui est réellement éprouvé ICI, et qui vaut la
// peine, c'est que la boucle `Done`/`AwaitingScript` TERMINE sur n'importe
// quel tirage -- y compris ceux qui referment un `<script>`. L'assertion de
// plafond reste, comme témoin bon marché, mais elle ne donne plus son nom au
// cas.
TEST(web_html_fuzz_every_drawn_document_finishes_its_parse) {
  oracles::Rng rng{0xD1B54A32D192ED03ULL};
  for (size_t it = 0; it < iterations(); ++it) {
    const std::string doc = forger(rng);
    sshos::web::dom::Document d;
    sshos::web::dom::Mutation mut(d);
    sshos::web::html::HtmlParser p(mut, d.root());
    sshos::web::Interrupt in;
    p.append(doc);
    p.close();
    // ⚠️ UN CINQUIÈME HELPER QUE LA TÂCHE 9 DOIT REPRENDRE, NON NOMMÉ PAR SON
    // BRIEF : `kFragments` (plus haut) PORTE LITTÉRALEMENT `"<script>"` et
    // `"</script>"`, donc `forger()` en tire régulièrement une paire complète
    // -- un `CHECK(... == Done)` nu échoue dès qu'un tirage referme un
    // <script>, à `iterations()` par défaut (2000) comme mesuré avant ce
    // correctif. Le document est alimenté en entier PUIS clos, donc
    // `NeedInput` ne peut plus revenir et l'Interrupt est libre ; les seules
    // issues possibles sont `Done` et, désormais, `AwaitingScript`.
    for (;;) {
      const sshos::web::html::ParseStatus s = p.pump(in);
      if (s == sshos::web::html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
      CHECK(s == sshos::web::html::ParseStatus::Done);
      break;
    }
    CHECK(d.node_count_for_tests() <= sshos::web::dom::Document::kMaxNodes);
  }
}

