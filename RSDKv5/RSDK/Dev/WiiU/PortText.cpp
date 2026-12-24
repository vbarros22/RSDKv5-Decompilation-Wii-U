#include "RSDK/Core/RetroEngine.hpp"
#include "RSDK/Dev/WiiU/PortText.hpp"

#if RETRO_USE_GAMEPAD_UI

#include <string.h>

using namespace RSDK;

enum { COLS = LANGUAGE_JP + 1 };

// One row per English string, columns in the game's language order: EN, FR, IT, GE, SP, JP. UTF-8 (citro2d's system
// font has the accents and the Japanese; so has the Wii U's). Kept about as long as the English: the cells are sized to it.
static const char *const kText[][COLS] = {
    // GAME tab
    { "MANIA MODE", "MODE MANIA", "MODALITÀ MANIA", "MANIA-MODUS", "MODO MANIA", "マニアモード" },
    { "ENCORE MODE", "MODE ENCORE", "MODALITÀ ENCORE", "ENCORE-MODUS", "MODO ENCORE", "アンコールモード" },
    { "TIME ATTACK", "CONTRE-LA-MONTRE", "GARA A TEMPO", "ZEITRENNEN", "CONTRARRELOJ", "タイムアタック" },
    { "COMPETITION", "COMPÉTITION", "COMPETIZIONE", "WETTKAMPF", "COMPETICIÓN", "対戦" },
    { "SAVE", "SAUVEGARDE", "SALVATAGGIO", "SPIELSTAND", "PARTIDA", "セーブ" },
    { "NO SAVE", "SANS SAUVEGARDE", "NESSUN SALVATAGGIO", "KEIN SPIELSTAND", "SIN PARTIDA", "セーブなし" },
    { "TIME", "TEMPS", "TEMPO", "ZEIT", "TIEMPO", "タイム" },
    { "RINGS", "ANNEAUX", "ANELLI", "RINGE", "ANILLOS", "リング" },
    { "SCORE", "SCORE", "PUNTEGGIO", "PUNKTE", "PUNTOS", "スコア" },
    { "LIVES", "VIES", "VITE", "LEBEN", "VIDAS", "残り" },
    { "EMERALDS", "ÉMERAUDES", "SMERALDI", "SMARAGDE", "ESMERALDAS", "エメラルド" },

    // OPTIONS tab
    { "AUTO", "AUTO", "AUTO", "AUTO", "AUTO", "自動" },
    { "ON", "OUI", "SÌ", "AN", "SÍ", "オン" },
    { "OFF", "NON", "NO", "AUS", "NO", "オフ" },
    { "SHOWN", "VISIBLE", "VISIBILE", "SICHTBAR", "VISIBLE", "表示" },
    { "HIDDEN", "CACHÉ", "NASCOSTO", "VERSTECKT", "OCULTO", "非表示" },
    { "THEME", "THÈME", "TEMA", "DESIGN", "TEMA", "テーマ" },
    { "CLASSIC", "CLASSIQUE", "CLASSICO", "KLASSISCH", "CLÁSICO", "クラシック" },
    { "THE COLOURS OF THIS SCREEN", "LES COULEURS DE CET ÉCRAN", "I COLORI DI QUESTO SCHERMO", "DIE FARBEN DIESES BILDSCHIRMS",
      "LOS COLORES DE ESTA PANTALLA", "この画面の色" },

    // Buttons, the stage list
    { "CLOSE", "FERMER", "CHIUDI", "SCHLIESSEN", "CERRAR", "閉じる" },
    { "BACK", "RETOUR", "INDIETRO", "ZURÜCK", "ATRÁS", "戻る" },
    { "INTRO", "INTRO", "INTRO", "INTRO", "INTRO", "イントロ" },
    { "INTRO (ALT. MUSIC)", "INTRO (MUSIQUE ALT.)", "INTRO (MUSICA ALT.)", "INTRO (ALT. MUSIK)", "INTRO (MÚSICA ALT.)", "イントロ (別の曲)" },

    // OPTIONS > EXTRAS, CAMERA
    { "EXTRAS", "EXTRAS", "EXTRA", "EXTRAS", "EXTRAS", "おまけ" },
    { "A TAB WITH IMMORTAL, AIR JUMP AND A STAGE SELECT", "UN ONGLET AVEC IMMORTEL, SAUT EN L'AIR ET UN CHOIX DES NIVEAUX",
      "UNA SCHEDA CON IMMORTALE, SALTO IN ARIA E UNA SCELTA DEI LIVELLI", "EIN REITER MIT UNSTERBLICH, LUFTSPRUNG UND EINER LEVELAUSWAHL",
      "UNA PESTAÑA CON INMORTAL, SALTO AÉREO Y UNA SELECCIÓN DE NIVELES", "無敵、空中ジャンプ、ステージセレクトのタブ" },

    { "CAMERA", "CAMÉRA", "TELECAMERA", "KAMERA", "CÁMARA", "カメラ" },
    { "AHEAD", "EN AVANT", "IN AVANTI", "VORAUS", "ADELANTE", "前方" },
    { "AHEAD MOVES THE VIEW AHEAD OF THE PLAYER AT HIGH SPEED AND BACK WHEN SLOWING DOWN",
      "EN AVANT DÉCALE LA VUE DEVANT LE JOUEUR À GRANDE VITESSE ET LA RAMÈNE QUAND IL RALENTIT",
      "IN AVANTI SPOSTA LA VISTA DAVANTI AL GIOCATORE AD ALTA VELOCITÀ E LA RIPORTA QUANDO RALLENTA",
      "VORAUS SCHIEBT DIE SICHT BEI HOHEM TEMPO VOR DEN SPIELER UND BEIM BREMSEN ZURÜCK",
      "ADELANTE MUEVE LA VISTA POR DELANTE DEL JUGADOR A GRAN VELOCIDAD Y LA DEVUELVE AL FRENAR",
      "前方：高速時は視点をプレイヤーの前方へ動かし、減速すると戻します" },

    // The EXTRAS tab
    { "IMMORTAL", "IMMORTEL", "IMMORTALE", "UNSTERBLICH", "INMORTAL", "無敵" },
    { "AIR JUMP", "SAUT EN L'AIR", "SALTO IN ARIA", "LUFTSPRUNG", "SALTO AÉREO", "空中ジャンプ" },
    { "STAGES", "NIVEAUX", "LIVELLI", "LEVELS", "NIVELES", "ステージ" },
    { "OPEN", "OUVRIR", "APRI", "ÖFFNEN", "ABRIR", "開く" },
    { "ENEMIES AND SPIKES DO NOT HURT, AND THERE IS NO DROWNING OR CRUSHING. PITS STILL KILL",
      "LES ENNEMIS ET LES PIQUES NE BLESSENT PAS, ON NE SE NOIE PAS ET ON N'EST PAS ÉCRASÉ. LES TROUS TUENT TOUJOURS",
      "NEMICI E PUNTE NON FANNO MALE, NON SI ANNEGA E NON SI VIENE SCHIACCIATI. I BURRONI UCCIDONO ANCORA",
      "GEGNER UND STACHELN TUN NICHT WEH, KEIN ERTRINKEN, KEIN ZERDRÜCKEN. ABGRÜNDE TÖTEN WEITERHIN",
      "LOS ENEMIGOS Y LOS PINCHOS NO HACEN DAÑO, NO TE AHOGAS NI TE APLASTAN. LOS PRECIPICIOS SIGUEN MATANDO",
      "敵とトゲでダメージを受けず、おぼれたり、つぶされたりしません。穴に落ちるとミスになります" },
    { "HOLD Y IN THE AIR TO KEEP RISING", "MAINTENEZ Y EN L'AIR POUR CONTINUER À MONTER", "TIENI PREMUTO Y IN ARIA PER CONTINUARE A SALIRE",
      "HALTE Y IN DER LUFT, UM WEITER ZU STEIGEN", "MANTÉN Y EN EL AIRE PARA SEGUIR SUBIENDO", "空中でYを押し続けると上昇し続けます" },
    { "GO STRAIGHT TO ANY STAGE OF THE GAME", "ALLEZ DIRECTEMENT À N'IMPORTE QUEL NIVEAU DU JEU", "VAI DIRETTAMENTE A QUALSIASI LIVELLO DEL GIOCO",
      "SPRINGE DIREKT IN JEDES LEVEL DES SPIELS", "VE DIRECTAMENTE A CUALQUIER NIVEL DEL JUEGO", "ゲームのどのステージにもすぐに行けます" },

    // The ACHIEVEMENTS tab; the descriptions are UserCore.cpp's (the names stay as they are: titles)
    { "UNLOCKED", "DÉBLOQUÉ", "SBLOCCATO", "FREIGESCHALTET", "DESBLOQUEADO", "達成" },
    { "LOCKED", "VERROUILLÉ", "BLOCCATO", "GESPERRT", "BLOQUEADO", "未達成" },
    { "NOTICE", "AVIS", "AVVISO", "HINWEIS", "AVISO", "通知" },
    { "SOUND", "SON", "SUONO", "TON", "SONIDO", "音" },
    { "ACHIEVEMENT!", "SUCCÈS !", "OBIETTIVO!", "ERFOLG!", "¡LOGRO!", "実績解除!" },
    { "Collect gold medallions in Blue Spheres Bonus stage", "Obtenez des médailles d'or dans le niveau bonus Blue Spheres", "Ottieni medaglie d'oro nel livello bonus Blue Spheres", "Hol Goldmedaillen in der Blue-Spheres-Bonusstage", "Consigue medallas de oro en la fase bonus de Blue Spheres", "ブルースフィアのボーナスステージで金メダルを集める" },
    { "Collect silver medallions in Blue Spheres Bonus stage", "Obtenez des médailles d'argent dans le niveau bonus Blue Spheres", "Ottieni medaglie d'argento nel livello bonus Blue Spheres", "Hol Silbermedaillen in der Blue-Spheres-Bonusstage", "Consigue medallas de plata en la fase bonus de Blue Spheres", "ブルースフィアのボーナスステージで銀メダルを集める" },
    { "Collect all seven Chaos Emeralds", "Obtenez les sept Émeraudes du Chaos", "Ottieni tutti e sette gli Smeraldi del Caos", "Sammle alle sieben Chaos-Smaragde", "Consigue las siete Esmeraldas del Caos", "カオスエメラルドを7つすべて集める" },
    { "Achieve any ending", "Atteignez une fin", "Raggiungi un finale qualsiasi", "Erreiche ein beliebiges Ende", "Consigue cualquier final", "いずれかのエンディングを見る" },
    { "Spin the Star Post!", "Faites tourner la borne !", "Fai girare il checkpoint!", "Dreh den Checkpoint!", "¡Haz girar el poste de control!", "スターポストを回そう!" },
    { "Find the hidden item boxes at the end of the Zone", "Trouvez les boîtes cachées à la fin de la zone", "Trova i monitor nascosti alla fine della zona", "Finde die versteckten Itemboxen am Ende der Zone", "Encuentra las cajas ocultas al final de la zona", "ゾーンの最後に隠されたアイテムボックスを見つける" },
    { "What would happen if you cross a bridge with a fire shield?", "Que se passe-t-il si vous traversez un pont avec un bouclier de feu ?", "Cosa succede se attraversi un ponte con uno scudo di fuoco?", "Was passiert, wenn du mit einem Feuerschild über eine Brücke läufst?", "¿Qué pasaría si cruzas un puente con un escudo de fuego?", "ファイアシールドで橋を渡ったらどうなる?" },
    { "Try for a 3 chain combo!", "Tentez un combo de 3 chaînes !", "Prova una combo da 3 catene!", "Versuch eine 3er-Kettenkombo!", "¡Intenta un combo de 3 cadenas!", "3連鎖を狙おう!" },
    { "Have your photos taken in Studiopolis Zone", "Faites-vous prendre en photo dans Studiopolis Zone", "Fatti fotografare in Studiopolis Zone", "Lass dich in der Studiopolis Zone fotografieren", "Hazte fotos en Studiopolis Zone", "スタジオポリスゾーンで写真を撮られよう" },
    { "Let the wind take you through", "Laissez le vent vous porter", "Lasciati trasportare dal vento", "Lass dich vom Wind tragen", "Deja que el viento te lleve", "風に運ばれよう" },
    { "Wreak havoc at the propaganda factory", "Semez le chaos dans l'usine de propagande", "Scatena il caos nella fabbrica di propaganda", "Richte Chaos in der Propagandafabrik an", "Causa estragos en la fábrica de propaganda", "プロパガンダ工場で大暴れしよう" },
    { "Get through Stardust Speedway Zone as quickly as possible", "Traversez Stardust Speedway Zone le plus vite possible", "Attraversa Stardust Speedway Zone il più in fretta possibile", "Durchquere die Stardust Speedway Zone so schnell wie möglich", "Cruza Stardust Speedway Zone lo más rápido posible", "スターダストスピードウェイゾーンをできるだけ速く駆け抜けよう" },
    { "We really like boats", "Nous aimons beaucoup les bateaux", "Ci piacciono molto le barche", "Wir mögen Boote sehr", "Nos gustan mucho los barcos", "ボートが大好き" },
    { "Try pushing a barrel to see how far it goes", "Poussez un tonneau pour voir jusqu'où il va", "Spingi un barile per vedere fin dove arriva", "Schieb ein Fass und schau, wie weit es rollt", "Empuja un barril a ver hasta dónde llega", "樽を押してどこまで行くか見てみよう" },
    { "You might have to submerge to find it", "Il faudra peut-être plonger pour le trouver", "Forse dovrai immergerti per trovarlo", "Vielleicht musst du abtauchen, um es zu finden", "Quizá tengas que sumergirte para encontrarlo", "見つけるには潜る必要があるかも" },
    { "Barrel through the lava, don't let anything stop you", "Foncez à travers la lave, que rien ne vous arrête", "Sfreccia nella lava, non lasciare che nulla ti fermi", "Brich durch die Lava, lass dich von nichts aufhalten", "Atraviesa la lava a toda velocidad, que nada te detenga", "溶岩を突き進め、何にも止められるな" },
    { "Gotta gacha 'em all", "Attrapez-les tous à la gacha", "Gachali tutti", "Schnapp sie dir alle aus der Gacha", "Hazte con todas las cápsulas", "ガチャを全部集めよう" },
    { "That elusive perfect run, only a professional can achieve", "Cette course parfaite que seul un pro peut réussir", "Quella corsa perfetta che solo un professionista può fare", "Der perfekte Lauf, den nur ein Profi schafft", "Esa partida perfecta que solo logra un profesional", "プロだけが成し遂げられる完璧な走り" },

    // Wii U: the GamePad
    { "GAMEPAD", "GAMEPAD", "GAMEPAD", "GAMEPAD", "GAMEPAD", "ゲームパッド" },
    { "SECOND SCREEN", "2E ÉCRAN", "2° SCHERMO", "2. BILDSCHIRM", "2.ª PANTALLA", "セカンド画面" },
    { "MIRROR", "MIROIR", "SPECCHIO", "SPIEGELN", "ESPEJO", "ミラー" },
    { "MIRROR SHOWS THE GAME ON THE GAMEPAD, OFF TURNS ITS SCREEN OFF. THE RIGHT STICK (PRESS IT) SWITCHES BETWEEN THIS SCREEN, MIRROR AND OFF; HOLDING THE TOUCH SCREEN FOR A SECOND ALSO BRINGS THIS SCREEN BACK",
      "MIROIR AFFICHE LE JEU SUR LE GAMEPAD, NON ÉTEINT SON ÉCRAN. LE STICK DROIT (ENFONCEZ-LE) PASSE DE CET ÉCRAN À MIROIR PUIS À NON ; GARDER LE DOIGT SUR L'ÉCRAN TACTILE UNE SECONDE RAMÈNE AUSSI CET ÉCRAN",
      "SPECCHIO MOSTRA IL GIOCO SUL GAMEPAD, NO NE SPEGNE LO SCHERMO. LA LEVETTA DESTRA (PREMILA) PASSA DA QUESTA SCHERMATA A SPECCHIO E A NO; TENERE PREMUTO LO SCHERMO TATTILE PER UN SECONDO RIPORTA ANCHE QUI",
      "SPIEGELN ZEIGT DAS SPIEL AUF DEM GAMEPAD, AUS SCHALTET SEINEN BILDSCHIRM AB. DER RECHTE STICK (DRÜCKEN) WECHSELT ZWISCHEN DIESEM BILDSCHIRM, SPIEGELN UND AUS; EINE SEKUNDE AUF DEM TOUCHSCREEN HALTEN HOLT DIESEN BILDSCHIRM AUCH ZURÜCK",
      "ESPEJO MUESTRA EL JUEGO EN EL GAMEPAD, NO APAGA SU PANTALLA. EL STICK DERECHO (PULSADO) CAMBIA ENTRE ESTA PANTALLA, ESPEJO Y NO; MANTENER PULSADA LA PANTALLA TÁCTIL UN SEGUNDO TAMBIÉN VUELVE AQUÍ",
      "ミラーはゲームパッドにゲーム画面を映し、オフは画面を消します。右スティックを押し込むと、この画面・ミラー・オフを切り替えます。タッチスクリーンを1秒押し続けてもこの画面に戻ります" },
    { "TV HUD", "HUD TÉLÉ", "HUD TV", "HUD TV", "HUD TV", "テレビのHUD" },
    { "AUTO HIDES THE GAME'S HUD ON THE TV WHILE THE GAME TAB SHOWS IT",
      "AUTO CACHE LE HUD DU JEU SUR LA TÉLÉ QUAND L'ONGLET JEU L'AFFICHE",
      "AUTO NASCONDE L'HUD DEL GIOCO SULLA TV MENTRE LA SCHEDA GIOCO LO MOSTRA",
      "AUTO BLENDET DAS HUD DES SPIELS AM FERNSEHER AUS, SOLANGE DER SPIEL-TAB ES ZEIGT",
      "AUTO OCULTA EL HUD DEL JUEGO EN LA TELE MIENTRAS LA PESTAÑA JUEGO LO MUESTRA",
      "自動ではゲームタブに表示中、テレビのゲームHUDを隠します" },
};

int Port::TextLanguage()
{
#if RETRO_REV02
    const int l = SKU::curSKU.language;
#else
    const int l = gameVerInfo.language;
#endif
    return l >= LANGUAGE_EN && l < COLS ? l : LANGUAGE_EN;
}

const char *Port::LanguageName()
{
    static const char *const kName[COLS] = { "ENGLISH", "FRANÇAIS", "ITALIANO", "DEUTSCH", "ESPAÑOL", "日本語" };
    return kName[TextLanguage()];
}

const char *Port::Tr(const char *english)
{
    const int l = TextLanguage();
    if (!english || l == LANGUAGE_EN)
        return english;
    for (unsigned i = 0; i < sizeof(kText) / sizeof(kText[0]); ++i)
        if (!strcmp(kText[i][0], english))
            return kText[i][l];
    return english;
}

#endif
