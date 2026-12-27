#include "menu_pages.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>
#include <filesystem>

#include "kernel.h"
#include "platform.h"
#include "services/services.h"
#include "settings.h"
#include "update.h"

namespace pages {
using namespace rmenu;
namespace {

const Phrase kWords[] = {
    {"Recompiled for PC", "Recompilado para PC", "Recompilé pour PC", "Für den PC rekompiliert", "Ricompilato per PC"},
    // recomplauncher.json
    {"Your decrypted copy of the European or American release: CTR-P-AVSZ, AVSP or AVSE (.3ds, .cci, .cxi or .cia)",
     "Tu copia descifrada de la versión europea o la americana: CTR-P-AVSZ, AVSP o AVSE (.3ds, .cci, .cxi o .cia)",
     "Votre copie déchiffrée de la version européenne ou américaine : CTR-P-AVSZ, AVSP ou AVSE (.3ds, .cci, .cxi ou .cia)",
     "Deine entschlüsselte Kopie der europäischen oder amerikanischen Version: CTR-P-AVSZ, AVSP oder AVSE (.3ds, .cci, .cxi oder .cia)",
     "La tua copia decifrata della versione europea o americana: CTR-P-AVSZ, AVSP o AVSE (.3ds, .cci, .cxi o .cia)"},
    {"Language", "Idioma", "Langue", "Sprache", "Lingua"},
    {"The game's texts and voices, from its next start. In English if your copy does not have it.",
     "Los textos y las voces del juego, desde la próxima vez que se abra. En inglés si tu copia no lo tiene.",
     "Les textes et les voix du jeu, à son prochain démarrage. En anglais si votre copie ne l'a pas.",
     "Texte und Stimmen des Spiels, ab dem nächsten Start. Auf Englisch, wenn deine Kopie sie nicht hat.",
     "I testi e le voci del gioco, dal prossimo avvio. In inglese se la tua copia non la ha."},
    {"System's", "El del sistema", "Celle du système", "Wie das System", "Quella del sistema"},
    {"Picture", "Imagen", "Image", "Bild", "Immagine"},
    {"Sound", "Sonido", "Son", "Ton", "Audio"},
    {"Screens", "Pantallas", "Écrans", "Bildschirme", "Schermi"},
    {"How the two screens share the window. Tab swaps them while playing.",
     "Cómo se reparten la ventana las dos pantallas. Con Tab se cambian una por otra al jugar.",
     "Comment les deux écrans se partagent la fenêtre. Tab les échange en jeu.",
     "Wie sich die beiden Bildschirme das Fenster teilen. Tab tauscht sie beim Spielen.",
     "Come i due schermi si dividono la finestra. Tab li scambia durante il gioco."},
    {"Stacked", "Una sobre otra", "L'un sur l'autre", "Übereinander", "Uno sopra l'altro"},
    {"Side by side", "Una al lado de otra", "Côte à côte", "Nebeneinander", "Affiancati"},
    {"Large top, small bottom", "Grande la de arriba", "Grand écran supérieur", "Oberer groß, unterer klein", "Grande quello superiore"},
    {"Top screen only", "Solo la de arriba", "Écran supérieur seul", "Nur der obere", "Solo quello superiore"},
    {"Bottom screen only", "Solo la de abajo", "Écran inférieur seul", "Nur der untere", "Solo quello inferiore"},
    {"Stacked, bottom first", "Una sobre otra, al revés", "L'un sur l'autre, inversés", "Übereinander, umgekehrt", "Uno sopra l'altro, invertiti"},
    {"A window for each screen", "Una ventana por pantalla", "Une fenêtre par écran", "Ein Fenster pro Bildschirm", "Una finestra per schermo"},
    {"To put each one on its own display. F11 makes the window you are in full screen.",
     "Para poner cada una en su monitor. Con F11, la ventana en la que estés pasa a pantalla completa.",
     "Pour mettre chacun sur son propre moniteur. F11 met la fenêtre active en plein écran.",
     "Um jeden auf einen eigenen Monitor zu legen. F11 schaltet das aktive Fenster auf Vollbild.",
     "Per mettere ciascuno sul proprio monitor. F11 porta a schermo intero la finestra attiva."},
    {"Full screen", "Pantalla completa", "Plein écran", "Vollbild", "Schermo intero"},
    {"Frame rate counter", "Contador de fps", "Compteur d'images", "Bildratenanzeige", "Contatore dei fotogrammi"},
    {"The other screen in a corner", "La otra pantalla, en una esquina", "L'autre écran dans un coin", "Der andere in einer Ecke",
     "L'altro schermo in un angolo"},
    {"When only one screen is shown. Tab swaps them; drag its tab to move it.",
     "Cuando se ve solo una. Con Tab se cambian; arrastra su pestaña para moverla.",
     "Quand un seul écran est affiché. Tab les échange ; faites glisser son onglet pour le déplacer.",
     "Wenn nur ein Bildschirm zu sehen ist. Tab tauscht sie; ziehe an seinem Griff, um ihn zu verschieben.",
     "Quando se ne vede solo uno. Tab li scambia; trascina la sua linguetta per spostarlo."},
    {"When it changes", "Cuando cambia", "Quand il change", "Wenn er sich ändert", "Quando cambia"},
    {"Always", "Siempre", "Toujours", "Immer", "Sempre"},
    {"Corner", "Esquina", "Coin", "Ecke", "Angolo"},
    {"Top right", "Arriba a la derecha", "En haut à droite", "Oben rechts", "In alto a destra"},
    {"Top left", "Arriba a la izquierda", "En haut à gauche", "Oben links", "In alto a sinistra"},
    {"Bottom right", "Abajo a la derecha", "En bas à droite", "Unten rechts", "In basso a destra"},
    {"Bottom left", "Abajo a la izquierda", "En bas à gauche", "Unten links", "In basso a sinistra"},
    {"Size in the corner", "Tamaño en la esquina", "Taille dans le coin", "Größe in der Ecke", "Dimensione nell'angolo"},
    {"Volume", "Volumen", "Volume", "Lautstärke", "Volume"},
    {"Game", "Juego", "Jeu", "Spiel", "Gioco"},
    {"Game speed", "Velocidad del juego", "Vitesse du jeu", "Spielgeschwindigkeit", "Velocità del gioco"},
    {"100% is the 3DS's. Everything follows it, music included.", "100% es la de la 3DS. Todo la sigue, también la música.",
     "100% est celle de la 3DS. Tout la suit, musique comprise.", "100% ist die des 3DS. Alles folgt ihr, auch die Musik.",
     "100% è quella del 3DS. Tutto la segue, anche la musica."},
    // over the game (overlay.cpp)
    {"Type with your keyboard   ·   Return confirms", "Escribe con tu teclado   ·   Intro acepta",
     "Écrivez avec votre clavier   ·   Entrée valide", "Schreibe mit deiner Tastatur   ·   Eingabe bestätigt",
     "Scrivi con la tua tastiera   ·   Invio conferma"},
    {"Version {} is out   ·   Esc to update", "Ha salido la versión {}   ·   Esc para actualizar",
     "La version {} est sortie   ·   Échap pour mettre à jour", "Version {} ist erschienen   ·   Esc zum Aktualisieren",
     "È uscita la versione {}   ·   Esc per aggiornare"},
    {"Version {} is downloaded   ·   Esc to install it", "La versión {} está descargada   ·   Esc para instalarla",
     "La version {} est téléchargée   ·   Échap pour l'installer", "Version {} ist heruntergeladen   ·   Esc zum Installieren",
     "La versione {} è stata scaricata   ·   Esc per installarla"},
    {"Version {} could not be installed   ·   Esc to see why", "No se ha podido instalar la versión {}   ·   Esc para ver por qué",
     "La version {} n'a pas pu être installée   ·   Échap pour savoir pourquoi",
     "Version {} konnte nicht installiert werden   ·   Esc zeigt, warum",
     "Non è stato possibile installare la versione {}   ·   Esc per sapere perché"},
    // the set-up's steps (tools/prepare.py)
    {"Copying the game's files", "Copiar los archivos del juego", "Copie des fichiers du jeu", "Spieldateien kopieren", "Copia dei file del gioco"},
    {"Translating the game's code", "Traducir el código", "Traduction du code", "Code übersetzen", "Traduzione del codice"},
    {"Translating the game's shaders", "Traducir los shaders", "Traduction des shaders", "Shader übersetzen", "Traduzione degli shader"},
    {"Compiling the game's code", "Compilar", "Compilation", "Kompilieren", "Compilazione"},
    {"The file cannot be read.", "El archivo no se puede leer.", "Le fichier ne peut pas être lu.", "Die Datei kann nicht gelesen werden.",
     "Il file non può essere letto."},
    {"This is not a 3DS game file. It has to be Professor Layton vs. Phoenix Wright: Ace Attorney, European or American (CTR-P-AVSZ, CTR-P-AVSP or CTR-P-AVSE), decrypted.",
     "Ese archivo no es un juego de 3DS. Tiene que ser Professor Layton vs. Phoenix Wright: Ace Attorney, el europeo o el americano (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), descifrado.",
     "Ce fichier n'est pas un jeu 3DS. Il faut la version européenne ou américaine de Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP ou CTR-P-AVSE), déchiffrée.",
     "Diese Datei ist kein 3DS-Spiel. Nötig ist das europäische oder amerikanische Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP oder CTR-P-AVSE), entschlüsselt.",
     "Questo file non è un gioco per 3DS. Serve la versione europea o americana di Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), decifrata."},
    {"This is another game or another region. It has to be Professor Layton vs. Phoenix Wright: Ace Attorney, European or American (CTR-P-AVSZ, CTR-P-AVSP or CTR-P-AVSE), decrypted.",
     "Es otro juego o de otra región. Tiene que ser Professor Layton vs. Phoenix Wright: Ace Attorney, el europeo o el americano (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), descifrado.",
     "C'est un autre jeu ou une autre région. Il faut la version européenne ou américaine de Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP ou CTR-P-AVSE), déchiffrée.",
     "Das ist ein anderes Spiel oder eine andere Region. Nötig ist das europäische oder amerikanische Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP oder CTR-P-AVSE), entschlüsselt.",
     "È un altro gioco o un'altra regione. Serve la versione europea o americana di Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), decifrata."},
    {"This copy is encrypted. It has to be Professor Layton vs. Phoenix Wright: Ace Attorney, European or American (CTR-P-AVSZ, CTR-P-AVSP or CTR-P-AVSE), decrypted.",
     "Esta copia está cifrada. Tiene que ser Professor Layton vs. Phoenix Wright: Ace Attorney, el europeo o el americano (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), descifrado.",
     "Cette copie est chiffrée. Il faut la version européenne ou américaine de Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP ou CTR-P-AVSE), déchiffrée.",
     "Diese Kopie ist verschlüsselt. Nötig ist das europäische oder amerikanische Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP oder CTR-P-AVSE), entschlüsselt.",
     "Questa copia è cifrata. Serve la versione europea o americana di Professor Layton vs. Phoenix Wright: Ace Attorney (CTR-P-AVSZ, CTR-P-AVSP o CTR-P-AVSE), decifrata."},
    {"Open the mods folder", "Abrir la carpeta de mods", "Ouvrir le dossier des mods", "Mod-Ordner öffnen", "Apri la cartella delle mod"},
    {"One folder for each mod, with its romfs inside; read at each start. The code of a mod is not applied.",
     "Una carpeta por mod, con su romfs dentro; se leen al abrir el juego. El código de un mod no se aplica.",
     "Un dossier par mod, avec son romfs à l'intérieur ; lus à chaque démarrage. Le code d'un mod n'est pas appliqué.",
     "Ein Ordner pro Mod mit seinem romfs darin; gelesen bei jedem Start. Der Code einer Mod wird nicht angewendet.",
     "Una cartella per ogni mod, con il suo romfs dentro; lette a ogni avvio. Il codice di una mod non viene applicato."},
    // saves
    {"No save yet", "Aún no hay ninguna", "Aucune pour l'instant", "Noch keiner", "Ancora nessuno"},
    {"Current save", "Partida actual", "Sauvegarde actuelle", "Aktueller Spielstand", "Salvataggio attuale"},
    {"Back up now", "Guardar una copia ahora", "Sauvegarder une copie", "Jetzt sichern", "Crea una copia ora"},
    {"Backed up", "Copia guardada", "Copie enregistrée", "Gesichert", "Copia creata"},
    {"It could not be done", "No se ha podido hacer", "Échec de l'opération", "Es hat nicht geklappt", "Operazione non riuscita"},
    {"Back up at each start", "Guardar una copia al empezar", "Copier à chaque démarrage", "Bei jedem Start sichern", "Crea una copia a ogni avvio"},
    {"The last 5 automatic copies are kept.", "Se conservan las 5 últimas copias automáticas.", "Les 5 dernières copies automatiques sont conservées.",
     "Die letzten 5 automatischen Kopien bleiben erhalten.", "Si conservano le ultime 5 copie automatiche."},
    {"Delete the current save", "Borrar la partida actual", "Supprimer la sauvegarde actuelle", "Aktuellen Spielstand löschen", "Elimina il salvataggio attuale"},
    {"The current save is deleted. A copy is kept with the others.", "Se borra la partida actual. Queda una copia con las demás.",
     "La sauvegarde actuelle est supprimée. Une copie est conservée avec les autres.",
     "Der aktuelle Spielstand wird gelöscht. Eine Kopie bleibt bei den anderen.", "Il salvataggio attuale viene eliminato. Una copia resta con le altre."},
    {"Copies", "Copias", "Copies", "Kopien", "Copie"},
    {"Go back to this copy", "Volver a esta copia", "Revenir à cette copie", "Zu dieser Kopie zurückkehren", "Torna a questa copia"},
    {"It takes the place of the current save, which is copied first.", "Sustituye a la partida actual, de la que antes se guarda una copia.",
     "Elle remplace la sauvegarde actuelle, copiée au préalable.", "Sie ersetzt den aktuellen Spielstand, der vorher gesichert wird.",
     "Prende il posto del salvataggio attuale, che prima viene copiato."},
    {"Delete this copy", "Borrar esta copia", "Supprimer cette copie", "Diese Kopie löschen", "Elimina questa copia"},
    {"This cannot be undone.", "No se puede deshacer.", "Cette action est irréversible.", "Das lässt sich nicht rückgängig machen.", "Non si può annullare."},
    {"Delete", "Borrar", "Supprimer", "Löschen", "Elimina"},
    // clock
    {"3DS clock", "Reloj de la 3DS", "Horloge de la 3DS", "Uhr des 3DS", "Orologio del 3DS"},
    {"Year", "Año", "Année", "Jahr", "Anno"},
    {"Month", "Mes", "Mois", "Monat", "Mese"},
    {"Day", "Día", "Jour", "Tag", "Giorno"},
    {"Hour", "Hora", "Heure", "Stunde", "Ora"},
    {"Minute", "Minuto", "Minute", "Minute", "Minuto"},
    {"Use the computer's clock", "Usar el reloj del ordenador", "Utiliser l'horloge de l'ordinateur", "Uhr des Computers verwenden",
     "Usa l'orologio del computer"},
    // updates
    {"Check for new versions", "Buscar versiones nuevas", "Rechercher les nouvelles versions", "Nach neuen Versionen suchen", "Cerca nuove versioni"},
    {"At each start, it asks GitHub for the latest version. Nothing else is sent.", "Al abrir, pregunta a GitHub por la última versión. No envía nada más.",
     "Au démarrage, demande à GitHub la dernière version. Rien d'autre n'est envoyé.",
     "Fragt bei jedem Start GitHub nach der neuesten Version. Sonst wird nichts gesendet.",
     "A ogni avvio chiede a GitHub l'ultima versione. Non invia altro."},
    {"Update to {}", "Actualizar a la {}", "Mettre à jour vers {}", "Auf {} aktualisieren", "Aggiorna alla {}"},
    {"Downloading {}", "Descargando la {}", "Téléchargement de {}", "{} wird heruntergeladen", "Download della {}"},
    {"Install {}", "Instalar la {}", "Installer {}", "{} installieren", "Installa la {}"},
    {"Unpacking", "Descomprimiendo", "Décompression", "Wird entpackt", "Estrazione"},
    {"{} is out: get it from GitHub", "Ha salido la {}: descárgala de GitHub", "{} est sortie : à télécharger sur GitHub",
     "{} ist da: auf GitHub herunterladen", "È uscita la {}: scaricala da GitHub"},
    {"This folder cannot be written to, so it cannot update itself.", "En esta carpeta no se puede escribir, así que no puede actualizarse solo.",
     "Ce dossier n'est pas accessible en écriture : pas de mise à jour automatique.",
     "In diesen Ordner kann nicht geschrieben werden, daher ist kein automatisches Update möglich.",
     "In questa cartella non si può scrivere, quindi non può aggiornarsi da solo."},
    {"It did not work: {}", "No ha funcionado: {}", "Échec : {}", "Es hat nicht geklappt: {}", "Non ha funzionato: {}"},
    {"It restarts and takes a few minutes to get ready. Your saves stay as they are; what the game has not saved is lost.",
     "Se reinicia y tarda unos minutos en prepararse. Tus partidas no se tocan; lo que el juego no haya guardado se pierde.",
     "Il redémarre et se prépare en quelques minutes. Vos sauvegardes ne changent pas ; ce que le jeu n'a pas enregistré est perdu.",
     "Es startet neu und braucht einige Minuten. Deine Spielstände bleiben; was das Spiel nicht gespeichert hat, geht verloren.",
     "Si riavvia e impiega qualche minuto a prepararsi. I salvataggi non cambiano; ciò che il gioco non ha salvato va perso."},
    // pause
    {"Restart the game", "Reiniciar el juego", "Redémarrer le jeu", "Spiel neu starten", "Riavvia il gioco"},
    {"Back to the start", "Volver al inicio", "Retour à l'accueil", "Zurück zum Start", "Torna all'inizio"},
    {"What the game has not saved is lost.", "Lo que el juego no haya guardado se pierde.", "Ce que le jeu n'a pas enregistré est perdu.",
     "Was das Spiel nicht gespeichert hat, geht verloren.", "Ciò che il gioco non ha salvato va perso."},
};

constexpr uint32_t kGold = 0xFFDCA443, kInk = 0xFF2A1C13;

void piece(kit::Ui &u, float x, float y, float s, uint32_t c) {  // the puzzle piece of packaging/icon.svg, for the background
    u.RectFill(x, y, x + s, y + s, c, 0);
    u.Disc(x + s * .5f, y - s * .21f, s * .22f, c);
    u.RectFill(x + s * .385f, y - s * .1f, x + s * .615f, y + 1, c, 0);
    u.Disc(x + s * 1.21f, y + s * .5f, s * .22f, c);
    u.RectFill(x + s - 1, y + s * .385f, x + s * 1.1f, y + s * .615f, c, 0);
}

std::string bare(const std::string &tag) { return tag.substr(tag.starts_with('v')); }
std::string kilobytes(u64 bytes) { return std::to_string((bytes + 1023) / 1024) + " KB"; }

Page saves(Menu &menu, const std::function<void()> &replaced) {
    Page p;
    Settings &s = g_settings;
    p.title = T("Saves");
    const std::string last = last_save();
    p.rows.push_back(Info("now", T("Current save"), last.empty() ? T("No save yet") : last));
    p.rows.push_back(Action("copy", T("Back up now"), [&menu] { menu.Say(T(save_backup_now() ? "Backed up" : "It could not be done")); }));
    p.rows.push_back(Toggle("auto", T("Back up at each start"), s.auto_backup, [](int on) { g_settings.auto_backup = on, settings_save(); },
                            T("The last 5 automatic copies are kept.")));
    p.rows.push_back(Action("folder", T("Open the folder"), [] { platform::open_folder(kernel::save_root()); }));
    if (save_exists()) {
        Row r = Action("delete", T("Delete the current save"), [&menu, replaced] {
            menu.Ask({T("Are you sure?"), T("The current save is deleted. A copy is kept with the others."), T("Delete"), "", true, [&menu, replaced] {
                          if (save_delete_current()) replaced();
                          else menu.Say(T("It could not be done"));
                      }});
        });
        r.destructive = true;
        p.rows.push_back(r);
    }
    const auto copies = save_backups();
    if (!copies.empty()) p.rows.push_back(Section(T("Copies")));
    for (const SaveBackup &b : copies) p.rows.push_back(Link("backup:" + b.name, b.name, kilobytes(b.bytes)));
    return p;
}

Page backup(const std::string &name, Menu &menu, const std::function<void()> &replaced) {
    Page p;
    p.title = name;
    const auto all = save_backups();
    const auto at = std::find_if(all.begin(), all.end(), [&](const SaveBackup &b) { return b.name == name; });
    if (at == all.end()) return p;
    p.rows.push_back(Action("restore", T("Go back to this copy"), [b = *at, &menu, replaced] {
        menu.Ask({T("Are you sure?"), T("It takes the place of the current save, which is copied first."), T("Go back to this copy"), "", false,
                  [b, &menu, replaced] {
                      if (save_restore(b)) replaced();
                      else menu.Say(T("It could not be done"));
                  }});
    }));
    Row r = Action("remove", T("Delete this copy"), [b = *at, &menu] {
        menu.Ask({T("Are you sure?"), T("This cannot be undone."), T("Delete"), "", true, [b, &menu] {
                      if (save_delete_backup(b)) menu.Back();
                      else menu.Say(T("It could not be done"));
                  }});
    });
    r.destructive = true;
    p.rows.push_back(r);
    return p;
}

// moves one field of the 3DS's date and keeps the rest
Row clock_row(const char *label, int tm::*field, int offset, int min, int max) {
    const std::tm now = platform::local_time(time(nullptr) + (time_t)g_settings.clock_offset);
    return Range(label, T(label), (float)(now.*field + offset), (float)min, (float)max, 1, [field, offset](float v) {
        const time_t real = time(nullptr);
        std::tm t = platform::local_time(real + (time_t)g_settings.clock_offset);
        t.*field = (int)v - offset, t.tm_isdst = -1;
        g_settings.clock_offset = (s64)(mktime(&t) - real);
        settings_save();
    });
}

Page clock_page() {
    Page p;
    p.title = T("3DS clock");
    p.rows = {clock_row("Year", &std::tm::tm_year, 1900, 2011, 2049), clock_row("Month", &std::tm::tm_mon, 1, 1, 12),
              clock_row("Day", &std::tm::tm_mday, 0, 1, 31), clock_row("Hour", &std::tm::tm_hour, 0, 0, 23),
              clock_row("Minute", &std::tm::tm_min, 0, 0, 59)};
    if (g_settings.clock_offset)
        p.rows.push_back(Action("real", T("Use the computer's clock"), [] { g_settings.clock_offset = 0, settings_save(); }));
    return p;
}

}  // namespace

void words() {
    static const bool added = (AddPhrases(kWords), true);
    (void)added;
    SetLang(language());
}

Look look() {
    words();
    Look l;
    l.title = "Professor Layton vs. Phoenix Wright", l.subtitle = T("Recompiled for PC");
    l.version = "layton-recomp " + (update::version().empty() ? "(dev)" : update::version());
    l.colours = {0xFF120C08, 0xFF2C1E14, 0xFF33261C, 0xFF4A3B2E, 0xFFF6EDE2, 0xFFBDAE9C, kGold, kInk};
    l.backdrop = [](kit::Ui &u) {
        piece(u, u.W() - 700, 330, 460, 0xFF35261A);
        piece(u, u.W() - 150, 760, 460, 0xFF2F2117);
    };
    return l;
}

Lang language() {
    switch (kernel::cfg_language()) {
    case 2: return Lang::Fr;
    case 3: return Lang::De;
    case 4: return Lang::It;
    case 5: return Lang::Es;
    default: return Lang::En;
    }
}

const Manifest &manifest() {
    static const Manifest m = [] {
        Manifest read;
        std::string error;
        if (!LoadManifest(update::manifest_file(), &read, &error)) LOG("menu: %s\n", error.c_str());
        return read;
    }();
    return m;
}

std::string settings_file() { return kernel::settings_file(); }

std::string last_save() {
    const time_t t = save_time();
    return t ? When(t, time(nullptr)) : "";
}

std::vector<Row> updates(Menu &menu) {
    const update::State u = update::state();
    const std::string version = bare(u.tag);
    Row r;
    if (u.step == update::NONE) return {};
    if (u.step == update::DOWNLOADING) {
        const std::string far = u.progress < 1 ? std::to_string((int)(u.progress * 100)) + " %" : T("Unpacking");
        return {Info("update", T("Downloading {}", version), far)};
    }
    if (u.step == update::READY) {
        r = Action("update", T("Install {}", version), [&menu, version] {
            menu.Ask({T("Install {}", version), T("It restarts and takes a few minutes to get ready. Your saves stay as they are; what the game has not saved is lost."),
                      T("Install {}", version), "", false, [] { update::install(); }});
        });
    } else if (!u.installable) {
        r = Action("update", T("{} is out: get it from GitHub", version), [] { SDL_OpenURL("https://github.com/adriadam10/layton-recomp/releases/latest"); },
                   T("This folder cannot be written to, so it cannot update itself."));
    } else {
        r = Action("update", T("Update to {}", version), [] { update::download(); }, u.step == update::FAILED ? T("It did not work: {}", u.error) : "");
    }
    r.news = true;
    return {r};
}

std::vector<Row> more_settings(Menu &) {
    std::vector<Row> rows{Link("clock", T("3DS clock"))};
    if (!g_mods_dir.empty())
        rows.push_back(Action("mods", T("Open the mods folder"), [] { platform::open_folder(g_mods_dir); },
                              T("One folder for each mod, with its romfs inside; read at each start. The code of a mod is not applied.")));
    if (update::packaged())
        rows.push_back(Toggle("check_updates", T("Check for new versions"), g_settings.check_updates, [](int on) { g_settings.check_updates = on, settings_save(); },
                              T("At each start, it asks GitHub for the latest version. Nothing else is sent.")));
    return rows;
}

Page page(const std::string &id, Menu &menu, const std::function<void()> &replaced) {
    if (id == "saves") return saves(menu, replaced);
    if (id == "clock") return clock_page();
    if (id.starts_with("backup:")) return backup(id.substr(7), menu, replaced);
    return {};
}

}  // namespace pages
