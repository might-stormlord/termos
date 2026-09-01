#include "web/loader/loader.hpp"

#include <fcntl.h>
#include <ftw.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstddef>
#include <optional>
#include <string>

#include "harness.hpp"
#include "web/engine/interrupt.hpp"
#include "web/url/url.hpp"

using namespace sshos::web;

namespace {

// Un répertoire jetable, détruit même si un REQUIRE renvoie tôt : RAII,
// même motif que la classe Tree de tests/test_files.cpp. FTW_PHYS N'EST
// PAS UNE PRÉCAUTION : sans lui nftw suivrait les liens symboliques, et
// effacer la CIBLE d'un lien serait le pire dégât qu'un test de fichiers
// puisse faire. FTW_DEPTH pour voir les enfants avant leur parent -- et le
// nettoyage porte sur l'ARBRE ENTIER sous root_, jamais seulement sur une
// liste de ce que ce fichier a lui-même créé.
class TempDir {
 public:
  TempDir() {
    char tpl[] = "/tmp/sshos-loader-XXXXXX";
    const char* made = ::mkdtemp(tpl);
    if (made != nullptr) root_ = made;
  }
  ~TempDir() {
    if (root_.empty()) return;
    ::nftw(
        root_.c_str(),
        [](const char* p, const struct stat*, int, struct FTW*) {
          ::remove(p);  // on continue quoi qu'il arrive
          return 0;
        },
        16, FTW_DEPTH | FTW_PHYS);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  [[nodiscard]] bool valid() const { return !root_.empty(); }
  const std::string& root() const { return root_; }

  std::string write_file(const std::string& name, const std::string& content) const {
    const std::string p = root_ + "/" + name;
    const int fd = ::open(p.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
      const ssize_t ignored = ::write(fd, content.data(), content.size());
      (void)ignored;
      ::close(fd);
    }
    return p;
  }

  std::string make_dir(const std::string& name) const {
    const std::string p = root_ + "/" + name;
    ::mkdir(p.c_str(), 0700);
    return p;
  }

  // Un fichier ÉNORME sans en écrire un seul octet : ftruncate en fait un
  // fichier CREUX, disponible en un instant même sur un disque réel.
  std::string make_sparse_file(const std::string& name, off_t size) const {
    const std::string p = root_ + "/" + name;
    const int fd = ::open(p.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
      const int ignored = ::ftruncate(fd, size);
      (void)ignored;
      ::close(fd);
    }
    return p;
  }

  std::string missing_path(const std::string& name) const { return root_ + "/" + name; }

 private:
  std::string root_;
};

Url file_url(const std::string& path) {
  Url u;
  u.scheme = "file";
  u.has_host = true;
  u.path = path;
  return u;
}

Url data_url(const std::string& opaque) {
  Url u;
  u.scheme = "data";
  u.has_host = false;
  u.path = opaque;
  return u;
}

}  // namespace

TEST(web_loader_reads_a_local_file) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string content = "Bonjour le monde\n";
  const std::string path = dir.write_file("page.html", content);

  Loader loader;
  const RequestId id = loader.start(Request{file_url(path)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK_EQ(r->id, id);
  CHECK(r->ok);
  CHECK_EQ(r->body, content);
  CHECK_EQ(r->mime, std::string("text/html"));
  CHECK(r->error.empty());
}

TEST(web_loader_names_the_reason_a_scheme_is_not_supported) {
  Loader loader;
  Url u;
  u.scheme = "https";
  u.has_host = true;
  u.host = "example.com";
  u.path = "/";
  (void)loader.start(Request{u});

  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  // NOMMÉE : le schéma en cause apparaît dans le message, jamais un
  // silence générique.
  CHECK(r->error.find("https") != std::string::npos);
  CHECK(r->error.find("schema") != std::string::npos);
  CHECK(r->body.empty());
}

TEST(web_loader_reports_a_missing_file_without_throwing) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string path = dir.missing_path("absent.txt");

  Loader loader;
  (void)loader.start(Request{file_url(path)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  CHECK(!r->error.empty());
  CHECK(r->body.empty());
  // LA RAISON PRÉCISE : un open() qui échoue, pas un échec générique
  // découvert plus tard (fstat sur un descripteur invalide donnerait aussi
  // un !ok, mais un message différent).
  CHECK(r->error.find("ouvrir") != std::string::npos);
}

TEST(web_loader_refuses_a_directory) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string sub = dir.make_dir("sousdossier");

  Loader loader;
  (void)loader.start(Request{file_url(sub)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  CHECK(!r->error.empty());
  // LA RAISON PRÉCISE, pas seulement « une erreur » : distingue le garde
  // explicite (fstat + S_ISDIR, avant toute lecture) d'un simple échec de
  // read() qui aurait fortuitement le même effet observable sur Linux.
  CHECK(r->error.find("repertoire") != std::string::npos);
}

TEST(web_loader_decodes_a_base64_data_url) {
  Loader loader;
  // "Hello, world!" encodé en base64.
  (void)loader.start(Request{data_url("text/plain;base64,SGVsbG8sIHdvcmxkIQ==")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->body, std::string("Hello, world!"));
  CHECK_EQ(r->mime, std::string("text/plain"));
}

TEST(web_loader_decodes_a_percent_encoded_data_url) {
  Loader loader;
  // « %21 » TOUT À LA FIN, SANS RIEN APRÈS : une lecture des deux chiffres
  // hexadécimaux hors bornes par un seul octet ne le décoderait pas.
  (void)loader.start(Request{data_url("text/plain,Bonjour%20le%20monde%21")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->body, std::string("Bonjour le monde!"));
  CHECK_EQ(r->mime, std::string("text/plain"));
}

TEST(web_loader_names_the_reason_a_data_url_has_no_comma) {
  Loader loader;
  (void)loader.start(Request{data_url("text/plain")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  // NOMMÉE, PAS SEULEMENT NON VIDE (revue finale du jalon 1, I1 de la
  // tranche 4) : ce cas n'assérait que `!error.empty()`, et remplacer tout
  // le message par « x » laissait la suite ENTIÈRE au vert -- alors que son
  // nom promet que la raison est NOMMÉE, et que son voisin
  // `..._a_scheme_is_not_supported` épingle bien, lui, son texte. Les trois
  // messages `data:` étaient mutuellement indiscernables pour la suite.
  CHECK(r->error.find("virgule") != std::string::npos);
  CHECK(r->error.find("data:") != std::string::npos);
  CHECK(r->body.empty());
}

TEST(web_loader_names_the_reason_a_base64_data_url_is_invalid) {
  Loader loader;
  // NOMMÉE, PAS SEULEMENT NON VIDE : même correctif que le cas précédent
  // (revue finale, I2 de la tranche 4) -- remplacer le message par « x »
  // laissait la suite entière au vert.
  // Un caractère hors alphabet base64.
  {
    (void)loader.start(Request{data_url("text/plain;base64,!!!!")});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(!r->ok);
    CHECK(r->error.find("base64") != std::string::npos);
    CHECK(r->error.find("invalide") != std::string::npos);
  }
  // Trop de bourrage « = » : au plus deux sont légitimes (un bloc de 4
  // caractères encode au moins un octet utile).
  {
    (void)loader.start(Request{data_url("text/plain;base64,A===")});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(!r->ok);
    CHECK(r->error.find("base64") != std::string::npos);
    CHECK(r->error.find("invalide") != std::string::npos);
  }
}

TEST(web_loader_rejects_a_data_url_over_the_ceiling) {
  Loader loader;

  // PILE à la limite : acceptée.
  {
    const std::string header = "text/plain,";
    const size_t body_len = Loader::kMaxDataUrlBytes - header.size();
    const std::string opaque = header + std::string(body_len, 'a');
    REQUIRE_EQ(opaque.size(), Loader::kMaxDataUrlBytes);

    (void)loader.start(Request{data_url(opaque)});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(r->ok);
  }

  // UN OCTET DE TROP : refusée, et nommée.
  {
    const std::string header = "text/plain,";
    const size_t body_len = Loader::kMaxDataUrlBytes - header.size() + 1;
    const std::string opaque = header + std::string(body_len, 'a');
    REQUIRE_EQ(opaque.size(), Loader::kMaxDataUrlBytes + 1);

    (void)loader.start(Request{data_url(opaque)});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(!r->ok);
    // LE TROISIÈME MESSAGE `data:`, épinglé lui aussi : la revue l'a noté
    // à côté de I1/I2 sans le compter, et les trois n'ont aucune raison
    // d'être discernables l'un de l'autre pour un lecteur mais pas pour la
    // suite. La BORNE elle-même est nommée, pas seulement le refus.
    CHECK(r->error.find("data:") != std::string::npos);
    CHECK(r->error.find(std::to_string(Loader::kMaxDataUrlBytes)) != std::string::npos);
  }
}

TEST(web_loader_cancel_makes_poll_forget_the_request) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string path_a = dir.write_file("a.txt", "A");
  const std::string path_b = dir.write_file("b.txt", "B");
  const std::string path_c = dir.write_file("c.txt", "C");

  Loader loader;
  const RequestId id_a = loader.start(Request{file_url(path_a)});
  // ANNULE LA REQUÊTE DU MILIEU, PAS LA PREMIÈRE : sinon ce cas ne
  // distinguerait pas « retire par identifiant » de « retire toujours la
  // première de la file », qui produiraient ici la même sortie observable.
  const RequestId id_b = loader.start(Request{file_url(path_b)});
  const RequestId id_c = loader.start(Request{file_url(path_c)});
  loader.cancel(id_b);

  Interrupt in;
  const std::optional<Response> first = loader.poll(in);
  REQUIRE(first.has_value());
  CHECK_EQ(first->id, id_a);
  CHECK_EQ(first->body, std::string("A"));

  const std::optional<Response> second = loader.poll(in);
  REQUIRE(second.has_value());
  CHECK_EQ(second->id, id_c);
  CHECK_EQ(second->body, std::string("C"));

  const std::optional<Response> third = loader.poll(in);
  CHECK(!third.has_value());
}

TEST(web_loader_poll_returns_nothing_when_nothing_was_started) {
  Loader loader;
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  CHECK(!r.has_value());
}

TEST(web_loader_stops_reading_a_huge_file_when_interrupted) {
  TempDir dir;
  REQUIRE(dir.valid());
  // SOUS LE PLAFOND DE Loader::kMaxFileBytes, ET C'EST NÉCESSAIRE : au-delà,
  // load_file() refuse AVANT la boucle de lecture (sur st_size), et ce cas
  // ne mesurerait plus l'interruption mais la borne de taille -- vert pour
  // la mauvaise raison. Creux : instantané même sur disque réel.
  const off_t taille = static_cast<off_t>(Loader::kMaxFileBytes) / 2;
  const std::string path = dir.make_sparse_file("enorme.bin", taille);

  Loader loader;
  (void)loader.start(Request{file_url(path)});

  // ARRÊT DÉJÀ ARMÉ avant le premier appel -- même motif que
  // web_page_layout_stops_when_interrupted dans test_web_page.cpp : la
  // lecture ne doit jamais vider le fichier entier avant qu'un arrêt
  // demandé n'aboutisse.
  Interrupt in;
  in.request_stop();
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  CHECK(!r->error.empty());
  CHECK(r->body.size() < static_cast<size_t>(taille));
}

TEST(web_loader_refuses_a_file_over_the_ceiling_and_names_the_limit) {
  // LE DÉFAUT (revue finale du jalon 1, I3 de la tranche 2) : `file:`
  // n'avait AUCUN plafond, là où `data:` en a un -- et le `fstat` était déjà
  // fait, `st_size` lu puis JETÉ. La mise en page amplifie de 2x à 15,5x, si
  // bien qu'un fichier local suffisait à franchir le RLIMIT_AS de 2 Gio du
  // bac à sable et à faire tomber le moteur, SANS que rien ne nomme la
  // raison -- alors que nommer la raison est le principe explicite de ce
  // module.
  TempDir dir;
  REQUIRE(dir.valid());

  // PILE à la limite : acceptée.
  {
    const std::string path =
        dir.make_sparse_file("pile.bin", static_cast<off_t>(Loader::kMaxFileBytes));
    Loader loader;
    (void)loader.start(Request{file_url(path)});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(r->ok);
    CHECK_EQ(r->body.size(), Loader::kMaxFileBytes);
  }

  // UN OCTET DE TROP : refusée, et la BORNE est nommée, pas seulement le
  // refus.
  {
    const std::string path =
        dir.make_sparse_file("trop.bin", static_cast<off_t>(Loader::kMaxFileBytes) + 1);
    Loader loader;
    (void)loader.start(Request{file_url(path)});
    Interrupt in;
    const std::optional<Response> r = loader.poll(in);
    REQUIRE(r.has_value());
    CHECK(!r->ok);
    CHECK(r->error.find("limite") != std::string::npos);
    CHECK(r->error.find(std::to_string(Loader::kMaxFileBytes)) != std::string::npos);
    CHECK(r->body.empty());
  }
}

TEST(web_loader_refuses_a_character_device_that_never_ends) {
  // `/dev/zero` PASSE LE CONTRÔLE S_ISDIR -- c'est un S_ISCHR -- et rend
  // 65 536 octets INDÉFINIMENT. Son `st_size` vaut 0, donc la garde posée
  // sur `st_size` ne le voit pas : c'est le contrôle POSTÉ DANS LA BOUCLE
  // qui l'arrête. Sans lui, `load_file()` bouclait jusqu'à `std::bad_alloc`,
  // non rattrapée, et le moteur mourait par SIGABRT.
  //
  // ⚠️ ET CE CAS SE TERMINE : c'est justement ce qu'il vérifie. Sans le
  // plafond, il ne rendrait jamais la main.
  Loader loader;
  (void)loader.start(Request{file_url("/dev/zero")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(!r->ok);
  CHECK(r->error.find("limite") != std::string::npos);
  CHECK(r->error.find("/dev/zero") != std::string::npos);
}

TEST(web_loader_guesses_text_plain_for_an_unknown_extension) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string content = "peu importe le contenu ici";
  const std::string path = dir.write_file("fichier.xyz", content);

  Loader loader;
  (void)loader.start(Request{file_url(path)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->mime, std::string("text/plain"));
}

TEST(web_loader_a_file_with_a_bom_gets_its_charset) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string path = dir.write_file("bom.html", "\xEF\xBB\xBF<p>salut</p>");

  Loader loader;
  (void)loader.start(Request{file_url(path)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->mime, std::string("text/html"));
  CHECK_EQ(r->charset, std::string("UTF-8"));
  // ⚠️ LE BOM RESTE DANS LE CORPS. C'est le décodeur qui le retire, pas le
  // chargeur : `body` porte les octets du fichier, et HtmlPage les conserve
  // BRUTS pour pouvoir les redécoder si un <meta> tardif contredit.
  CHECK_EQ(r->body.substr(0, 3), std::string("\xEF\xBB\xBF"));
}

TEST(web_loader_a_file_without_a_bom_leaves_the_charset_empty) {
  TempDir dir;
  REQUIRE(dir.valid());
  const std::string path = dir.write_file("nu.html", "<p>salut</p>");

  Loader loader;
  (void)loader.start(Request{file_url(path)});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->charset.empty());   // le chargeur ne DEVINE pas : decide() décidera
}

TEST(web_loader_a_data_url_moves_the_charset_out_of_the_mime) {
  Loader loader;
  (void)loader.start(Request{data_url("text/html;charset=iso-8859-1,%3Cp%3E%E9%3C/p%3E")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);
  CHECK_EQ(r->mime, std::string("text/html"));          // SANS le paramètre
  CHECK_EQ(r->charset, std::string("windows-1252"));    // CANONIQUE, pas l'alias
  CHECK_EQ(r->body, std::string("<p>\xE9</p>"));
}

TEST(web_loader_a_data_url_with_an_unknown_charset_still_serves_its_body) {
  Loader loader;
  (void)loader.start(Request{data_url("text/html;charset=shift_jis,abc")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK(r->ok);                                  // un paramètre inconnu est IGNORÉ,
  CHECK_EQ(r->body, std::string("abc"));         // jamais un refus
  CHECK(r->charset.empty());
  CHECK_EQ(r->mime, std::string("text/html"));   // et il est retiré du mime quand même
}

TEST(web_loader_a_data_url_keeps_a_parameter_that_is_not_charset) {
  Loader loader;
  (void)loader.start(Request{data_url("text/html;boundary=xyz,abc")});
  Interrupt in;
  const std::optional<Response> r = loader.poll(in);
  REQUIRE(r.has_value());
  CHECK_EQ(r->mime, std::string("text/html;boundary=xyz"));
  CHECK(r->charset.empty());
}
