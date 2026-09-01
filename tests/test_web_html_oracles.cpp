// LES TROIS ORACLES DU §16.1, ÉCRITS AVANT LE RESTE DU TOKENISEUR.
//
// Contre le tokeniseur RÉDUIT de la tâche 2 ils ne trouvent rien : c'est normal,
// et c'est la preuve qu'ils tournent. Ils deviennent le filet dans lequel la
// tâche 5 fera atterrir soixante-treize états neufs.
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "harness.hpp"
#include "html_oracles.hpp"
#include "web/dom/write_outcome.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"

TEST(web_html_oracle_o1_the_token_stream_ignores_the_feed_schedule) {
  // CE QU'IL TUE : tout état laissé dans une variable LOCALE à travers un
  // `return` -- le défaut qu'un tokeniseur suspendable INVENTE -- et toute
  // comparaison multi-octets qui ne lit pas closed().
  //
  // TROIS AXES DE DÉCOUPAGE : un seul bloc (la référence), UN OCTET PAR
  // TRANCHE (le pire cas), et N TRANCHES ALÉATOIRES tirées d'une graine
  // nommée -- un échec se rejoue depuis cette graine seule.
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    CHECK(!ref.stuck);
    oracles::FeedPlan un_octet;
    un_octet.slices = {1};
    oracles::FeedPlan irregulier;
    irregulier.slices = {3, 1, 7, 2, 11, 1, 5};
    const oracles::Run a = oracles::drive(doc, un_octet);
    const oracles::Run b = oracles::drive(doc, irregulier);
    CHECK(!a.stuck);
    CHECK(!b.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());
    CHECK_EQ(oracles::same_stream(ref, b), std::string());

    for (uint64_t graine : {uint64_t{1}, uint64_t{0x9E3779B97F4A7C15ULL},
                            uint64_t{20260827}, uint64_t{0xDEADBEEFCAFEBABEULL}}) {
      oracles::Rng rng{graine};
      oracles::FeedPlan alea;
      alea.slices = oracles::tranches_aleatoires(rng, 32);
      const oracles::Run c = oracles::drive(doc, alea);
      CHECK(!c.stuck);
      CHECK_EQ(oracles::same_stream(ref, c),
               std::string());  // graine dans alea.slices, rejouable
    }
  }
}

TEST(web_html_oracle_o1_the_token_stream_ignores_interruptions) {
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan hache;
    hache.slices = {5, 1, 3};
    hache.interrupt_always = true;
    const oracles::Run a = oracles::drive(doc, hache);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());
  }
  // ⚠️ ET LA REPRISE DOIT AVOIR EU LIEU. Un `Interrupt` qui ne coupe jamais
  // rendrait ce cas vert sans rien exercer : c'est exactement le test
  // complaisant que le §16.3 interdit.
  oracles::FeedPlan hache;
  hache.interrupt_always = true;
  const oracles::Run gros = oracles::drive(std::string(20000, 'x'), hache);
  CHECK(gros.interruptions > 0);
  CHECK_EQ(oracles::same_stream(oracles::drive(std::string(20000, 'x'), {}), gros),
           std::string());
}

TEST(web_html_oracle_o1_the_token_stream_ignores_compaction) {
  // kCompactAt abaissé à 64 octets : un document de quelques kilo-octets
  // compacte des dizaines de fois pendant sa tokenisation.
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    oracles::FeedPlan serre;
    serre.slices = {17};
    serre.compact_at = 64;
    const oracles::Run a = oracles::drive(doc, serre);
    CHECK(!a.stuck);
    CHECK_EQ(oracles::same_stream(ref, a), std::string());

    // ⚠️ ET UN SEUIL SOUS LA MARGE DE RECONSOMMATION (16 < kUnconsumeMargin,
    // qui vaut 64) : c'est alors la MARGE qui doit dominer, pas le seuil.
    // Sans le second terme du garde de compact(), `drop = pos_ -
    // kUnconsumeMargin` deborde par en dessous et le tampon part en morceaux.
    oracles::FeedPlan minuscule;
    minuscule.slices = {5};
    minuscule.compact_at = 16;
    const oracles::Run m = oracles::drive(doc, minuscule);
    CHECK(!m.stuck);
    CHECK_EQ(oracles::same_stream(ref, m), std::string());
  }
  oracles::FeedPlan serre;
  serre.slices = {17};
  serre.compact_at = 64;
  const oracles::Run gros = oracles::drive("<p>" + std::string(8000, 'a') + "</p>", serre);
  CHECK(gros.compactions > 0);   // sinon le cas ci-dessus ne prouve rien
}

TEST(web_html_oracle_o1_the_token_stream_ignores_the_three_axes_at_once) {
  // ⚠️ LES TROIS AXES CROISÉS, SOUS UNE COMPARAISON DE **VALEURS**. Les trois
  // cas ci-dessus les prennent un par un : découpage seul, interruption seule,
  // compaction seule. Le seul croisement de la suite vivait dans le plan
  // `serre` d'O3 -- qui n'appelle que `check_partition()`, aveugle aux `kind`,
  // aux noms, aux attributs et aux `char32_t`. Un défaut qui n'apparaît que
  // sous interruption ET compaction simultanées n'était vu par rien.
  size_t interruptions = 0, compactions = 0;
  for (const std::string& doc : oracles::corpus()) {
    const oracles::Run ref = oracles::drive(doc, {});
    CHECK(!ref.stuck);
    for (const std::vector<size_t>& tranches :
         {std::vector<size_t>{13}, std::vector<size_t>{1}, std::vector<size_t>{7, 1, 29}}) {
      oracles::FeedPlan croise;
      croise.slices = tranches;
      croise.interrupt_always = true;
      croise.compact_at = 64;
      const oracles::Run a = oracles::drive(doc, croise);
      CHECK(!a.stuck);
      CHECK_EQ(oracles::same_stream(ref, a), std::string());
      interruptions += a.interruptions;
      compactions += a.compactions;
    }
  }
  // ⚠️ ET LES DEUX AXES DOIVENT AVOIR MORDU EN MÊME TEMPS. Mesuré : sans le
  // document balisé de plus de 256 octets ajouté au corpus, UN SEUL des dix
  // documents subissait une interruption, et c'était 4 096 fois 'x' -- aucune
  // interruption ne tombait dans un nom de balise ni sur une frontière.
  std::fprintf(stderr, "  [O1] axes croises : %zu interruptions, %zu compactions\n",
               interruptions, compactions);
  CHECK(interruptions > 0);
  CHECK(compactions > 0);
}

TEST(web_html_oracle_o1_an_interruption_lands_inside_a_tag_not_only_in_text) {
  // ⚠️ CE QUE LE COMPTE GLOBAL NE DIT PAS : *OÙ* l'interruption tombe. Toutes
  // celles d'O1 tombaient au milieu d'une suite de caractères identiques ; ici
  // on vérifie qu'au moins une tombe alors que le tokeniseur est DANS une
  // balise -- un nom, un attribut, une valeur -- c'est-à-dire là où la tâche 5
  // posera ses soixante-treize états.
  std::string doc;
  for (int i = 0; i < 60; ++i) {
    doc += "<p class=c" + std::to_string(i) + " id='i" + std::to_string(i) + "'>mot</p>";
  }
  sshos::web::html::InputStream in;
  sshos::web::html::Tokenizer tok(in);
  sshos::web::Interrupt intr(sshos::web::Interrupt::Source([] { return true; }));
  in.append(doc);
  in.close();
  size_t dans_une_balise = 0, total = 0;
  for (;;) {
    sshos::web::html::Token t;
    const sshos::web::html::Yield y = tok.next(t, intr);
    if (y == sshos::web::html::Yield::Interrupted) {
      ++total;
      if (tok.state_for_tests() != sshos::web::html::TokState::Data) ++dans_une_balise;
      intr.reset();
      continue;
    }
    if (y == sshos::web::html::Yield::Token) continue;
    break;
  }
  std::fprintf(stderr, "  [O1] interruptions dans une balise : %zu sur %zu\n",
               dans_une_balise, total);
  CHECK(total > 0);
  CHECK(dans_une_balise > 0);
}

TEST(web_html_oracle_o2_an_insertion_equals_the_concatenated_document) {
  // POUR TOUT DOCUMENT D ET TOUTE CHAÎNE **NON VIDE** B : alimenter D EN
  // ENTIER, tokeniser jusqu'à `s`, écrire B au point d'insertion, reprendre.
  // Le flux doit être identique à celui d'une tokenisation d'un seul bloc de
  // D[0,s) + B + D[s,·).
  const std::string d = "<p>avant</p><p>apres</p>";
  const std::string b = "<b>ins</b>";
  size_t mid_total = 0;
  std::set<size_t> points;
  for (size_t s = 0; s <= d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = b;
    plan.write_at = s;
    const oracles::Run avec = oracles::drive(d, plan);
    CHECK(!avec.stuck);
    CHECK(!avec.slices_ignores);
    mid_total += avec.midbuffer_insertions;
    points.insert(avec.inserted_at);
    const std::string concat = d.substr(0, avec.inserted_at) + b + d.substr(avec.inserted_at);
    const oracles::Run ref = oracles::drive(concat, {});
    // ⚠️ LES DÉCALAGES SONT COMPARÉS AUSSI, ET C'EST PLUS FORT QUE LE §16.1.
    // La spec autorise une DIFFÉRENCE de décalages (« les octets insérés
    // héritent du décalage du point d'insertion ») : cette clause a été écrite
    // pour un tampon en CORDE. Avec un tampon PLAT et pos() = base_ + indice,
    // insérer à `at` renumérote la queue exactement comme la concaténation le
    // ferait, et les deux flux coïncident au décalage près de RIEN. Si cette
    // assertion tombe, c'est un DÉFAUT d'insert_at(), pas une licence pour
    // relâcher l'oracle.
    CHECK_EQ(oracles::same_stream(ref, avec), std::string());
  }
  // ⚠️ LA PARADE MÉCANIQUE DU §16.1, ET ELLE N'EST PAS DÉCORATIVE. Une
  // insertion qui tombe toujours à buf_.size() est un `append` NU : jamais un
  // memmove, jamais un rebasage, et l'oracle passe au vert en ne prouvant
  // rien. UN LOT OÙ CE COMPTEUR RESTE À ZÉRO ÉCHOUE.
  std::fprintf(stderr, "  [O2] insertions a `at < buf_.size()` : %zu sur %zu positions\n",
               mid_total, d.size() + 1);
  CHECK(mid_total > 0);
  // ⚠️ ET LA BOUCLE EST MOINS FINE QU'ELLE N'EN A L'AIR, ALORS ON LE MESURE.
  // Les 25 valeurs de `write_at` ne donnent que 15 points d'insertion DISTINCTS :
  // le pilote ne reprend la main qu'à une FRONTIÈRE DE JETON, donc les dix
  // positions intérieures à une balise (1, 2 dans `<p>` ; 9, 10, 11 dans
  // `</p>` ; 13, 14 ; 21, 22, 23) ne sont jamais atteintes. C'est fidèle au J3
  // -- le point d'insertion réel est là où `pump()` suspend, donc une frontière
  // -- mais `for (s = 0; s <= d.size(); ++s)` donnait l'apparence d'un balayage
  // exhaustif qu'il n'a pas. Le nombre est asserté pour que sa dérive se voie.
  std::fprintf(stderr, "  [O2] points d'insertion distincts : %zu sur %zu valeurs balayees\n",
               points.size(), d.size() + 1);
  CHECK_EQ(points.size(), size_t{15});
}

TEST(web_html_oracle_o2_two_writes_come_out_in_order) {
  // LA LOI D'ORDRE. DEUX DES TROIS CONCEPTIONS INDÉPENDANTES ont inséré
  // bêtement à pos_ sans avancer le point d'insertion : elles sortaient
  // « gras<b> ».
  sshos::web::html::InputStream in;
  in.append("Z");
  in.push_insertion_point();
  CHECK(in.write_at_insertion_point("<b>") == sshos::web::dom::WriteOutcome::Written);
  CHECK(in.write_at_insertion_point("gras") == sshos::web::dom::WriteOutcome::Written);
  in.pop_insertion_point();
  in.close();
  std::string lu;
  for (int c = in.next(); c >= 0; c = in.next()) lu += static_cast<char>(c);
  CHECK_EQ(lu, std::string("<b>grasZ"));
}

TEST(web_html_oracle_o2_concatenation_equals_two_writes) {
  // LA LOI DE CONCATÉNATION : write("A"); write("B") == write("AB").
  // ⚠️ LES DEUX PLANS DIFFÈRENT VRAIMENT (write_in_two_halves). Une rédaction
  // comparait ici deux FeedPlan identiques : une égalité vraie par
  // construction, c'est-à-dire un cas qui n'asserte rien.
  const std::string d = "<p>avant</p><p>apres</p>";
  oracles::FeedPlan un_seul;
  un_seul.write = "AB";
  un_seul.write_at = 8;
  oracles::FeedPlan deux;
  deux.write = "AB";
  deux.write_at = 8;
  deux.write_in_two_halves = true;
  const oracles::Run a = oracles::drive(d, un_seul);
  const oracles::Run b = oracles::drive(d, deux);
  CHECK(!a.stuck);
  CHECK(!b.stuck);
  CHECK_EQ(a.inserted_at, b.inserted_at);
  CHECK_EQ(oracles::same_stream(a, b), std::string());
  // Et la version « deux écritures », menée à la main sur le flux nu.
  sshos::web::html::InputStream s1, s2;
  s1.append("Q"); s1.push_insertion_point();
  (void)s1.write_at_insertion_point("A");
  (void)s1.write_at_insertion_point("B");
  s2.append("Q"); s2.push_insertion_point();
  (void)s2.write_at_insertion_point("AB");
  s1.close(); s2.close();
  std::string l1, l2;
  for (int c = s1.next(); c >= 0; c = s1.next()) l1 += static_cast<char>(c);
  for (int c = s2.next(); c >= 0; c = s2.next()) l2 += static_cast<char>(c);
  CHECK_EQ(l1, l2);
  CHECK_EQ(l1, std::string("ABQ"));
}

TEST(web_html_oracle_o2_a_write_plan_says_when_it_ignores_its_slices) {
  // ⚠️ LE CONFLIT DE PARAMÈTRES, RENDU BRUYANT. `drive()` alimente le document
  // EN ENTIER dès que `plan.write` est non vide -- c'est la lettre d'O2, et
  // c'est voulu -- donc `plan.slices` est alors IGNORÉ. Le geste était muet :
  // un auteur de la tâche 5 qui écrit `plan.slices = {1}; plan.write = "x";`
  // obtenait un plan qui a l'air croisé, ne l'est pas, et passe au vert en ne
  // prouvant pas ce qu'il croit. Le pilote le DIT désormais, et chaque cas à
  // écriture asserte `!slices_ignores`.
  const std::string d = "<p>abc</p>";
  oracles::FeedPlan muet;
  muet.write = "Z";
  muet.write_at = 3;
  muet.slices = {1};
  const oracles::Run r = oracles::drive(d, muet);
  CHECK(r.slices_ignores);
  oracles::FeedPlan propre;
  propre.write = "Z";
  propre.write_at = 3;
  const oracles::Run q = oracles::drive(d, propre);
  CHECK(!q.slices_ignores);
  // ET LA PREUVE QUE `slices` EST BIEN INERTE : les deux plans, dont l'un
  // demande des tranches d'un octet, produisent le MÊME flux.
  CHECK_EQ(oracles::same_stream(r, q), std::string());
  CHECK_EQ(r.inserted_at, q.inserted_at);
}

TEST(web_html_oracle_o2_an_insertion_survives_a_compacting_feed) {
  // UNE INSERTION DANS UN FLUX QUI A DÉJÀ COMPACTÉ TRENTE FOIS. C'est le
  // rebasage de `pos_` et de `base_` qui est en jeu ici, PAS celui des points
  // d'insertion : les 30 compactions ont toutes lieu dans `next()`, avant le
  // `push` ou après le `pop`. Le croisement, lui, est le cas suivant -- et
  // c'est le compteur `compactions_pendant_insertion` qui les distingue.
  const std::string d = "<p>" + std::string(2000, 'a') + "</p><p>fin</p>";
  oracles::FeedPlan plan;
  plan.compact_at = 128;
  plan.write = "<b>ins</b>";
  plan.write_at = 1500;
  const oracles::Run avec = oracles::drive(d, plan);
  CHECK(!avec.stuck);
  CHECK(!avec.slices_ignores);
  CHECK(avec.compactions > 0);            // sinon le cas ne prouve rien
  CHECK(avec.midbuffer_insertions > 0);   // sinon c'est un append nu
  const std::string concat =
      d.substr(0, avec.inserted_at) + plan.write + d.substr(avec.inserted_at);
  CHECK_EQ(oracles::same_stream(oracles::drive(concat, {}), avec), std::string());
}

TEST(web_html_oracle_o2_a_compaction_between_two_writes_rebases_the_insertion_point) {
  // ⚠️ LE CROISEMENT, ET C'EST LUI QUE LE NOM DE L'ANCIEN CAS PROMETTAIT SANS
  // JAMAIS LE LIVRER. Mesuré sur le premier jet : 2 739 compactions et 246
  // insertions en milieu de tampon dans le lot d'O3, et **ZÉRO** compaction
  // survenue PENDANT qu'un point d'insertion était vivant. Deux statistiques
  // vraies séparément qui ne composent pas -- la même famille de piège que les
  // deux formes dégénérées du §16.1, un cran plus subtil. La parade est du même
  // genre : une statistique DU CROISEMENT, et un lot où elle reste à zéro
  // ÉCHOUE.
  //
  // LE SCÉNARIO EST CELUI DU J3 : un script écrit deux fois de suite, et la
  // compaction tombe entre les deux écritures. La seconde doit atterrir au
  // point REBASÉ. Sans `ip -= drop`, elle atterrit `drop` octets trop loin --
  // dans la queue, pas derrière la première écriture.
  const std::string d = "<p>" + std::string(300, 'a') + "</p><p>fin</p>";
  oracles::FeedPlan plan;
  plan.write = "<b>ins</b>";
  plan.write_at = 100;
  plan.write_in_two_halves = true;        // sans quoi le rebasage n'est vu par personne
  plan.compact_at_pendant_ecriture = 64;  // le seuil descend sous pos_ APRÈS le push
  const oracles::Run avec = oracles::drive(d, plan);
  CHECK(!avec.stuck);
  CHECK(!avec.slices_ignores);
  CHECK(avec.midbuffer_insertions > 0);
  std::fprintf(stderr, "  [O2] compactions PENDANT l'insertion vivante : %zu (total %zu)\n",
               avec.compactions_pendant_insertion, avec.compactions);
  CHECK(avec.compactions_pendant_insertion > 0);
  const std::string concat =
      d.substr(0, avec.inserted_at) + plan.write + d.substr(avec.inserted_at);
  CHECK_EQ(oracles::same_stream(oracles::drive(concat, {}), avec), std::string());
}

TEST(web_html_oracle_o3_the_spans_partition_the_document) {
  // UNE SEULE ASSERTION, ET C'EST ELLE QUI REND LES DÉCALAGES DIGNES DE
  // CONFIANCE POUR text_in_range(). Ce qu'elle tue : la compaction qui oublie
  // de rebaser.
  oracles::FeedPlan bloc;
  oracles::FeedPlan un_octet;
  un_octet.slices = {1};
  oracles::FeedPlan serre;
  serre.slices = {13};
  serre.interrupt_always = true;
  serre.compact_at = 64;
  for (const std::string& doc : oracles::corpus()) {
    if (doc.empty()) continue;   // un document vide n'a qu'un EofToken en [0,0)
    for (const oracles::FeedPlan& plan : {bloc, un_octet, serre}) {
      const oracles::Run r = oracles::drive(doc, plan);
      CHECK(!r.stuck);
      CHECK_EQ(oracles::check_partition(r), std::string());
    }
  }
}

TEST(web_html_oracle_o3_the_spans_partition_the_document_under_insertion) {
  // LA DÉGRADATION ANNONCÉE PAR LE §16.1 (« non décroissante ») N'A PAS LIEU :
  // le tampon est PLAT, l'insertion renumérote la queue, et la partition reste
  // EXACTE, sur [0, |D| + |B|). Exercé, et non supposé.
  //
  // ⚠️ ET LE DOCUMENT EST LONG EXPRÈS. Une rédaction posait `compact_at = 96`
  // sur un document de 31 octets : la compaction exige `pos_ > kUnconsumeMargin`
  // (64), donc elle n'y survenait JAMAIS, et le paramètre était décoratif --
  // l'oracle annonçait « sous compaction » et ne compactait rien. Mesuré : 0
  // compaction sur les 31 plans. Les compteurs ci-dessous ferment ce trou de la
  // même façon que `mid_total` ferme celui d'O2 : par une statistique, pas par
  // une intention.
  std::string d;
  for (int i = 0; i < 20; ++i) d += "<p>bloc" + std::to_string(i) + "</p>";
  size_t compactions = 0, mid_total = 0, croisements = 0, plans_croises = 0;
  for (size_t s = 1; s < d.size(); ++s) {
    oracles::FeedPlan plan;
    plan.write = "<i>x</i>";
    plan.write_at = s;
    plan.compact_at = 80;                  // compaction PENDANT l'alimentation
    plan.write_in_two_halves = true;
    plan.compact_at_pendant_ecriture = 8;  // ... ET pendant l'insertion vivante
    const oracles::Run r = oracles::drive(d, plan);
    CHECK(!r.stuck);
    CHECK(!r.slices_ignores);
    CHECK_EQ(oracles::check_partition(r), std::string());
    compactions += r.compactions;
    mid_total += r.midbuffer_insertions;
    croisements += r.compactions_pendant_insertion;
    if (r.compactions_pendant_insertion > 0) ++plans_croises;
  }
  std::fprintf(stderr,
               "  [O3] sous insertion : %zu compactions dont %zu PENDANT une "
               "insertion vivante (%zu plans sur %zu), %zu insertions a "
               "`at < buf_.size()`\n",
               compactions, croisements, plans_croises, d.size() - 1, mid_total);
  CHECK(compactions > 0);   // sinon « sous compaction » est un mot, pas un fait
  CHECK(mid_total > 0);     // sinon c'est un append nu
  // ⚠️ ET LE CROISEMENT DES DEUX, QUI EST LA SEULE CHOSE QUI EXERCE LE
  // REBASAGE (3). `compactions > 0` et `mid_total > 0` étaient vrais AVANT
  // cette ligne, et ce compteur valait zéro.
  CHECK(croisements > 0);
}
