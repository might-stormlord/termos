#include "web/loader/loader.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "web/text/sniff.hpp"

namespace sshos::web {
namespace {

// ------------------------------------------------------------- généralités

[[nodiscard]] bool ascii_hex_digit(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

[[nodiscard]] int hex_value(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c - 'A' + 10;
}

// Comparaison insensible à la casse, ASCII seulement -- suffisant pour
// « ;base64 » et les extensions de fichier, jamais utilisée ailleurs.
[[nodiscard]] bool ci_equals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    unsigned char ca = static_cast<unsigned char>(a[i]);
    unsigned char cb = static_cast<unsigned char>(b[i]);
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32);
    if (ca != cb) return false;
  }
  return true;
}

// Décodage indulgent : un « % » non suivi de deux chiffres hexadécimaux
// passe tel quel -- même algorithme que percent_decode() de web/url, mais
// DUPLIQUÉ plutôt qu'exposé depuis url.cpp, qui le garde privé à dessein
// (détail d'analyse interne, pas un service public du module URL).
[[nodiscard]] std::string percent_decode_bytes(std::string_view in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    const unsigned char b = static_cast<unsigned char>(in[i]);
    if (b == '%' && i + 2 < in.size() &&
        ascii_hex_digit(static_cast<unsigned char>(in[i + 1])) &&
        ascii_hex_digit(static_cast<unsigned char>(in[i + 2]))) {
      out += static_cast<char>(hex_value(static_cast<unsigned char>(in[i + 1])) * 16 +
                                hex_value(static_cast<unsigned char>(in[i + 2])));
      i += 2;
    } else {
      out += static_cast<char>(b);
    }
  }
  return out;
}

// RFC 4648, alphabet standard. nullopt si l'entrée n'est pas un base64
// valide (longueur, caractère hors alphabet, bourrage mal placé) -- jamais
// une exception, jamais des octets devinés au hasard.
[[nodiscard]] std::optional<std::string> decode_base64(std::string_view in) {
  auto value = [](unsigned char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };

  const size_t len = in.size();
  if (len == 0) return std::string();
  if (len % 4 != 0) return std::nullopt;

  size_t pad = 0;
  while (pad < 2 && pad < len && in[len - 1 - pad] == '=') ++pad;
  const size_t data_len = len - pad;

  std::string out;
  out.reserve((len / 4) * 3);
  unsigned buffer = 0;
  int bits = 0;
  for (size_t i = 0; i < data_len; ++i) {
    const int v = value(static_cast<unsigned char>(in[i]));
    if (v < 0) return std::nullopt;
    buffer = (buffer << 6) | static_cast<unsigned>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += static_cast<char>((buffer >> bits) & 0xFF);
    }
  }
  return out;
}

// Devine un type MIME depuis l'extension du chemin, JAMAIS depuis le
// contenu -- un repli EXPLICITE sur "text/plain" pour tout ce que la
// table ne connaît pas, plutôt qu'une chaîne vide ou un silence. La table
// reste minuscule à dessein : chaque entrée ajoutée ici sans un cas qui
// l'exerce redeviendrait une survivante de mutation invisible. « text/html »
// a désormais un LECTEUR -- make_page(), web/engine/make_page.hpp (J2).
[[nodiscard]] std::string guess_mime_from_extension(const std::string& path) {
  struct Entry {
    std::string_view ext;
    std::string_view mime;
  };
  static constexpr Entry kTable[] = {
      {".html", "text/html"},
      {".htm", "text/html"},
  };

  const size_t slash = path.find_last_of('/');
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
    return "text/plain";
  }
  const std::string_view ext(path.data() + dot, path.size() - dot);
  for (const Entry& e : kTable) {
    if (ci_equals(ext, e.ext)) return std::string(e.mime);
  }
  return "text/plain";
}

// -------------------------------------------------------------- file:

void load_file(const std::string& raw_path, Response& resp, Interrupt& in) {
  const std::string path = percent_decode_bytes(raw_path);

  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    resp.ok = false;
    resp.error = "impossible d'ouvrir " + path + " : " + std::strerror(errno);
    return;
  }

  // GARDE RAII : plusieurs chemins de sortie plus bas, et aucun ne doit
  // oublier le descripteur.
  struct FdGuard {
    int fd;
    ~FdGuard() {
      if (fd >= 0) ::close(fd);
    }
  } guard{fd};

  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    resp.ok = false;
    resp.error = "impossible d'analyser " + path + " : " + std::strerror(errno);
    return;
  }

  // LE PIÈGE NOMMÉ PAR LA TÂCHE : open() sur un répertoire RÉUSSIT, seule
  // une lecture y échouerait (EISDIR). Vérifier ici, AVANT toute lecture,
  // rend le refus déterministe plutôt que de dépendre d'un errno de
  // plateforme.
  if (S_ISDIR(st.st_mode)) {
    resp.ok = false;
    resp.error = path + " est un repertoire, pas un fichier";
    return;
  }

  // LE PLAFOND, ANNONCÉ AVANT D'ALLOUER QUOI QUE CE SOIT quand la taille est
  // connue -- c'est-à-dire pour un fichier RÉGULIER. `st_size` était déjà lu
  // ici et n'était utilisé par personne (revue finale, I3 de la tranche 2).
  const std::string trop_gros =
      path + " depasse la limite de " + std::to_string(Loader::kMaxFileBytes) + " octets";
  if (S_ISREG(st.st_mode) && st.st_size >= 0 &&
      static_cast<size_t>(st.st_size) > Loader::kMaxFileBytes) {
    resp.ok = false;
    resp.error = trop_gros;
    return;
  }

  std::string body;
  std::array<char, 1 << 16> buffer{};
  for (;;) {
    // LA COUTURE DE LA TÂCHE 6, DEUXIÈME APPELANT RÉEL (après
    // PlainTextPage::layout, tâche 7) : un chargement de fichier énorme
    // ne doit pas vider le fichier entier avant qu'un Stop puisse aboutir.
    in.poll();
    if (in.stopped()) {
      resp.ok = false;
      resp.error = "chargement interrompu";
      resp.body = std::move(body);
      return;
    }

    const ssize_t n = ::read(fd, buffer.data(), buffer.size());
    // SURVIVANTE ACCEPTÉE, PAS UNE ÉQUIVALENCE (campagne de la tâche 9,
    // M8_read_error_ignored) : ce garde EST nécessaire -- read() échoue
    // réellement sur un descripteur par ailleurs valide (ENOSPC sur un
    // pipe, EIO matériel...) -- mais aucune technique portable et
    // déterministe, sans privilèges élevés, ne force cette panne depuis un
    // test sur un fichier régulier déjà ouvert et déjà passé au crible de
    // S_ISDIR. Retirer ce garde ne fait échouer aucun des cas de
    // test_web_loader.cpp : c'est un trou de test ASSUMÉ, documenté ici
    // plutôt que meublé d'un test fragile qui simulerait la panne sans la
    // provoquer vraiment.
    if (n < 0) {
      resp.ok = false;
      resp.error = "erreur de lecture sur " + path + " : " + std::strerror(errno);
      resp.body = std::move(body);
      return;
    }
    if (n == 0) break;  // EOF
    // ET LE MÊME PLAFOND PENDANT LA LECTURE, parce que `st_size` NE DIT
    // RIEN pour un fichier de caractères : `/dev/zero` est un S_ISCHR de
    // taille 0 qui rend 65 536 octets indéfiniment. Sans ce contrôle-ci, la
    // garde ci-dessus ne couvrait que la moitié des cas -- et c'est
    // justement l'autre moitié qui faisait tomber le moteur.
    if (body.size() + static_cast<size_t>(n) > Loader::kMaxFileBytes) {
      resp.ok = false;
      resp.error = trop_gros;
      return;
    }
    body.append(buffer.data(), static_cast<size_t>(n));
  }

  resp.ok = true;
  resp.mime = guess_mime_from_extension(path);
  // L'ÉCRIVAIN DE `Response::charset`, ET IL NE LIT QUE LE BOM (§5.2). Le
  // chargeur n'analyse pas de HTML : y chercher un <meta charset> créerait
  // l'arête web/loader -> web/html, qui n'a AUCUNE raison d'exister. Le
  // <meta> est reniflé plus haut, dans HtmlPage, par text::decide().
  // ⚠️ LU AVANT LE std::move CI-DESSOUS, évidemment -- et c'est le genre de
  // ligne qu'un correctif ultérieur déplace sans y penser.
  if (const auto e = text::bom(std::string_view(body).substr(0, std::min<size_t>(body.size(), 3)))) {
    resp.charset = std::string(text::label_of(*e));
  }
  resp.body = std::move(body);
}

// -------------------------------------------------------------- data:

void load_data_url(const std::string& opaque, Response& resp) {
  // LA BORNE, VÉRIFIÉE AVANT TOUT DÉCODAGE : ne jamais allouer sur la
  // seule foi de la taille d'une chaîne arrivée de la barre d'adresse (et
  // demain, d'une page distante).
  if (opaque.size() > Loader::kMaxDataUrlBytes) {
    resp.ok = false;
    resp.error = "data: url au-dela de la limite de " +
                 std::to_string(Loader::kMaxDataUrlBytes) + " octets";
    return;
  }

  const size_t comma = opaque.find(',');
  if (comma == std::string::npos) {
    resp.ok = false;
    resp.error = "data: url sans virgule separant l'en-tete et le corps";
    return;
  }

  std::string header = opaque.substr(0, comma);
  const std::string_view payload(opaque.data() + comma + 1, opaque.size() - comma - 1);

  bool is_base64 = false;
  constexpr std::string_view kBase64Suffix = ";base64";
  if (header.size() >= kBase64Suffix.size() &&
      ci_equals(std::string_view(header).substr(header.size() - kBase64Suffix.size()),
                kBase64Suffix)) {
    is_base64 = true;
    header.resize(header.size() - kBase64Suffix.size());
  }

  // LE PARAMÈTRE `;charset=`, RETIRÉ DE `mime` ET DÉPOSÉ DANS `charset`
  // (§5.2). ⚠️ UN PARAMÈTRE INCONNU EST IGNORÉ, PAS REFUSÉ : le corps reste
  // servi. Une page à demi lisible bat une page absente, et `shift_jis`
  // (satellite J5a) est le cas normal, pas l'attaque.
  // ⚠️ ET IL SORT DU MIME DANS LES DEUX CAS, connu ou non : make_page()
  // compare le type de média SANS SES PARAMÈTRES, et laisser un `charset`
  // inconnu derrière lui ferait dépendre le branchement d'une étiquette
  // qu'on vient justement de déclarer inconnue.
  for (size_t p = header.find(';'); p != std::string::npos; p = header.find(';', p + 1)) {
    const size_t eq = header.find('=', p + 1);
    if (eq == std::string::npos) break;
    std::string_view cle(header.data() + p + 1, eq - p - 1);
    while (!cle.empty() && (cle.front() == ' ' || cle.front() == '\t')) cle.remove_prefix(1);
    while (!cle.empty() && (cle.back() == ' ' || cle.back() == '\t')) cle.remove_suffix(1);
    if (!ci_equals(cle, "charset")) continue;
    size_t fin = header.find(';', eq + 1);
    if (fin == std::string::npos) fin = header.size();
    const std::string valeur = header.substr(eq + 1, fin - eq - 1);
    if (const auto enc = text::encoding_from_label(valeur)) {
      resp.charset = std::string(text::label_of(*enc));  // CANONIQUE, pas l'alias
    }
    header.erase(p, fin - p);
    break;
  }
  resp.mime = header.empty() ? "text/plain" : header;

  if (is_base64) {
    std::optional<std::string> decoded = decode_base64(payload);
    if (!decoded) {
      resp.ok = false;
      resp.error = "data: corps base64 invalide";
      return;
    }
    resp.body = std::move(*decoded);
  } else {
    resp.body = percent_decode_bytes(payload);
  }
  resp.ok = true;
}

// -------------------------------------------------------------- aiguillage

// L'AIGUILLAGE DE SCHÉMA, ÉCRIT AVANT L'IMPLÉMENTATION (§14.1) : file: et
// data: sont servis, TOUT AUTRE SCHÉMA REND UNE ERREUR NOMMÉE plutôt qu'un
// silence. Le jour où web/http existe, brancher https: (et http:) ici est
// LE CHANGEMENT D'UNE LIGNE -- et ce changement d'une ligne EST la preuve
// que ce switch avait un appelant.
[[nodiscard]] Response process_request(RequestId id, const Request& req, Interrupt& in) {
  Response resp;
  resp.id = id;

  const std::string& scheme = req.url.scheme;
  if (scheme == "file") {
    load_file(req.url.path, resp, in);
  } else if (scheme == "data") {
    load_data_url(req.url.path, resp);
  } else {
    resp.ok = false;
    resp.error = "schema non supporte : " + scheme;
  }
  return resp;
}

}  // namespace

RequestId Loader::start(Request r) {
  const RequestId id = next_id_++;
  pending_.push_back(Pending{id, std::move(r)});
  return id;
}

std::optional<Response> Loader::poll(Interrupt& in) {
  if (pending_.empty()) return std::nullopt;
  Pending item = std::move(pending_.front());
  pending_.erase(pending_.begin());
  return process_request(item.id, item.request, in);
}

void Loader::cancel(RequestId id) {
  for (auto it = pending_.begin(); it != pending_.end(); ++it) {
    if (it->id == id) {
      pending_.erase(it);
      return;
    }
  }
}

}  // namespace sshos::web
