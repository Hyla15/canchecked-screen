# Opdracht: ESP32 CAN-dashboard voor ECU-data (start met ME442)

## Doel
Bouw firmware voor een ESP32 die als **alleen-lezen** dashboard live data van een aftermarket ECU over CAN-bus uitleest en op een klein TFT-scherm toont. De eerste ECU is een **ME442** in een Mazda MX-5 NB.

Het belangrijkste uitgangspunt: **DBC uploaden en klaar.** Via een website op de ESP32 upload ik een DBC-bestand (van ME442, ECUMaster EMU, Haltech of vergelijkbaar), en het dashboard werkt daarna zonder dat ik nog iets hoef in te stellen. Koppelen en corrigeren met de hand bestaat alleen als vangnet voor als de automatische koppeling iets fout doet, en zit weggestopt onder "Geavanceerd".

De code komt op GitHub. Code, comments en commit-berichten in het Engels; overleg met mij in het Nederlands.

## Platform en framework (vaste keuzes)
- **PlatformIO + Arduino-framework**, op een recente Arduino-core 3.x (ESP-IDF 5.x eronder). Controleer zelf welk platform/welke versie dat in PlatformIO oplevert en leg de versies vast in `platformio.ini`.
- Gebruik de ESP-IDF-API's waar die beter zijn dan de Arduino-wrappers: **TWAI-driver** voor CAN, OTA met app-rollback, LittleFS.
- Werk met **FreeRTOS-taken**:
  - CAN-ontvangst in een eigen taak met hoge prioriteit, zodat een trage webpagina of schermupdate nooit frames laat missen;
  - decoderen naar een gedeelde, thread-safe tabel met actuele waarden (met timestamp per waarde, zodat je ziet wanneer data "stale" is);
  - display, webserver en WiFi in aparte taken.
- Display via **LovyanGFX**, met type en pinnen in te stellen tijdens runtime (uit de config, niet tijdens compileren). UI eventueel met LVGL als het geheugen het toelaat.
- Hardware: ESP32 (welke variant ik heb, vraag je mij eerst) + **SN65HVD230**-transceiver. Houd rekening met een ESP32 zonder PSRAM: wees zuinig met schermbuffers.

## CAN-gedrag
- De firmware **verstuurt nooit applicatieframes** en stuurt niets in de auto aan; alleen lezen en weergeven.
- Let op: als de ESP32 en de ECU de enige twee nodes zijn, moet de ESP32 frames wel ACK'en, anders gaat de ECU in de fout. Gebruik dus normale modus (zonder te zenden) als standaard, met listen-only als optie in de config.
- Bitrate per profiel instelbaar (in ieder geval 250k, 500k en 1M). Een DBC bevat meestal geen bitrate: bied een automatische bitrate-detectie aan (de bekende snelheden kort in listen-only proberen totdat er foutloze frames binnenkomen), met handmatige keuze als terugval.
- Ondersteun standaard (11-bit) én extended (29-bit) ID's.

## Profielen
- Je kunt **meerdere profielen** bewaren (bijv. "ME442", "EMU Black") en in de web-interface één als actief kiezen. Een nieuw profiel maak je door een DBC te uploaden; het wordt na uploaden automatisch actief.
- Een profiel bestaat uit drie lagen, elk apart opgeslagen op LittleFS:
  1. **Het originele DBC-bestand**, ongewijzigd, plus bestandsnaam en uploaddatum. Zo kun je later altijd zien waar een profiel vandaan komt, en de DBC in de browser opnieuw openen.
  2. **De gedecodeerde signaaldefinities** als JSON, met per signaal dezelfde velden als in een DBC: bericht-ID, extended ja/nee, startbit, lengte, bytevolgorde (Intel/little-endian én Motorola/big-endian volgens de DBC-conventie), signed/unsigned, factor, offset, min/max, eenheid en multiplexing (multiplexer-signaal + multiplex-waarde). Een bereik van `[0|0]` betekent "niet opgegeven" en mag nooit gebruikt worden om waarden af te kappen.
  3. **Mapping + overrides**: welk signaal bij welk logisch kanaal hoort, en eventuele handmatige correcties. Deze zijn gekoppeld aan bericht + signaalnaam (niet alleen naam: dezelfde signaalnaam kan in meerdere berichten voorkomen).
- De rest van de firmware werkt met **logische kanalen** (`rpm`, `tps`, `map`, `clt`, `iat`, `afr`/`lambda`, `afr_target`, `batt`, `ign_adv`, `oil_press`, `oil_temp`, `fuel_press`, `egt1`, `gear`, `speed`, `protection_flags`, ...) en weet niets van ID's of bytes. Zo blijven layout en waarschuwingen werken als je van ECU wisselt.
- Daarnaast kan elk ander signaal uit de DBC als "vrij" signaal op het scherm, zonder dat het een logisch kanaal is.
- Upload je een nieuwe DBC voor een bestaand profiel (bijv. na een firmware-update van de ECU), dan **blijven mapping en overrides behouden**. Je krijgt een duidelijke melding als een gekoppeld signaal niet meer bestaat of anders gedefinieerd is (ander bericht, andere startbit, schaal of lengte).
- Elk profiel heeft een versieveld, zodat een nieuwere firmware oude profielen kan migreren in plaats van instellingen kwijt te raken.
- Ontwerp het schema zo dat request/response (polling) later kan worden toegevoegd, maar implementeer in v1 alleen ECU's die zelf data uitzenden.

## Automatische koppeling (dit moet zonder ingrijpen werken)
Na het uploaden van een DBC koppelt de web-interface zelf signalen aan logische kanalen:
- Een ingebouwde **namenlijst** per kanaal met gangbare varianten (bijv. `rpm`: `RPM`, `EngineSpeed`, `ENG_RPM`, `Engine_RPM`; `clt`: `CLT`, `CoolantTemp`, `ECT`, `Water_Temp`, ...), niet hoofdlettergevoelig en met `_`/spaties genegeerd. Zorg dat de namen uit de DBC's van ME442, ECUMaster EMU en Haltech er in ieder geval in staan; haal die uit hun openbare documentatie of DBC's.
- **Controleer met eenheid en bereik**: een temperatuurkanaal moet een temperatuur-eenheid hebben, en zet waar nodig zelf om (Kelvin → °C, lambda ↔ AFR, psi → kPa, °F → °C).
- **Gebruik live data als scheidsrechter**: zijn er meerdere kandidaten (bijv. `Vehicle_Speed` in zowel een bericht van de ECU als een bericht náár de ECU), kies dan het signaal uit een bericht dat ook echt op de bus voorbijkomt. Berichten die nooit binnenkomen negeren, en in de interface als "niet ontvangen" markeren.
- **Plausibiliteitscheck** op live waarden: valt een gekoppeld kanaal duidelijk buiten een redelijk bereik (bijv. koelvloeistof 900 °C, RPM 60.000 stationair), toon dan een waarschuwing in de web-interface. Dat is de manier om een verkeerde DBC of verkeerde versie te ontdekken.
- Kanalen waarvoor niets gevonden wordt, worden gewoon niet getoond; geen foutmelding.
- Na uploaden: een korte samenvatting ("12 kanalen gekoppeld, 3 berichten niet ontvangen"), waar ik niets mee hóéf te doen.
- De actieve schermlayout vult zich automatisch met de belangrijkste gekoppelde kanalen (via de standaardvoorkeur van de slots), zodat er direct na uploaden iets zinnigs op het scherm staat.

## Web-interface (draait op de ESP32)
- WiFi: de ESP32 zet een eigen **access point** op (bijv. "MX5-Dash", met wachtwoord) en kan tegelijk verbinden met een thuisnetwerk (STA), zodat ik ook in de garage vanaf mijn laptop kan werken. Instelbaar: AP altijd aan, of alleen de eerste minuten na het starten.
- Bouw de webbestanden **gecomprimeerd in de firmware** in, zodat één `.bin` altijd compleet is.
- **Geoptimaliseerd voor de telefoon (mobile-first)**: ik configureer en update hem vooral met mijn telefoon, in of naast de auto.
  - Ontwerp eerst voor een smal scherm in staande stand (vanaf ~360 px breed); op een laptop mag het breder worden, maar de telefoon is leidend.
  - Grote aanraakvlakken (minimaal ~44 px), geen hover-afhankelijke bediening, invoervelden met het juiste toetsenbord (numeriek voor getallen).
  - Navigatie die met één duim werkt (bijv. een tabbalk onderaan), geen brede tabellen waar je horizontaal door moet scrollen: lange lijsten zoals signalen en sniffer-frames als kaarten of inklapbare rijen.
  - Donker thema als standaard (prettig in de auto en 's avonds), goed leesbaar in de zon.
  - **Werkt volledig offline**: op het access point van de ESP32 heeft de telefoon geen internet, dus geen CDN's, externe fonts of libraries. Alles zit in de firmware; houd het klein (vanilla JS of een heel lichte library).
  - Na verbinden met het access point opent de pagina vanzelf (**captive portal**). Daarnaast bereikbaar via een vast IP (192.168.4.1) en via mDNS (`mx5dash.local`). Laat op de pagina zien hoe je hem terugvindt.
  - Houd rekening met telefoons die een WiFi zonder internet loslaten of naar mobiele data omschakelen: de pagina moet na een verbroken verbinding zelf opnieuw verbinden (ook de WebSocket), zonder dat ingevulde gegevens verloren gaan.
  - Bestanden kiezen (DBC, firmware, back-up) moet werken via de bestandskiezer van iOS en Android; filter niet zo streng op MIME-type dat `.dbc`- of `.bin`-bestanden niet te selecteren zijn.
  - Test de interface in de mobiele weergave van een browser (Chrome DevTools) en op een echte telefoon, zowel iOS Safari als Android Chrome.
- Het **parsen van DBC-bestanden gebeurt in de browser (JavaScript)**, niet op de ESP32. De ESP32 krijgt het originele bestand (om te bewaren) en de kant-en-klare JSON. Ook grote DBC's met honderden berichten moeten werken; de ESP32 decodeert alleen de signalen die gekoppeld of op het scherm gezet zijn.
- Pagina's:
  1. **Live**: actuele waarden van alle gekoppelde kanalen via WebSocket, plus of er CAN-data binnenkomt en eventuele plausibiliteitswaarschuwingen.
  2. **Profielen**: lijst van profielen, actief profiel kiezen, DBC uploaden (nieuw profiel of bestaand bijwerken), hernoemen, verwijderen, exporteren/importeren als bestand (DBC + mapping + overrides samen).
  3. **Display**:
     - **Waardes aan/uit**: een lijst van alle beschikbare kanalen (gekoppelde logische kanalen + vrije signalen) met per waarde een schakelaar om hem wel of niet te tonen, en per waarde naam/label, eenheid en decimalen.
     - **Layout kiezen**: de beschikbare schermlayouts als kaarten met een kleine voorbeeldweergave; met één tik kies je de actieve layout.
     - **Waardes op hun plek zetten**: per vak (slot) van de gekozen layout kies je welke waarde daar komt, of je laat de layout de aangezette waardes zelf in volgorde verdelen (standaard). Volgorde aanpassen met omhoog/omlaag-knoppen (geen drag-and-drop dat slecht werkt op een telefoon).
     - Instellingen per layout worden apart bewaard, zodat wisselen tussen layouts je indeling niet weggooit.
     - Schermtype en pinnen, helderheid en kleurthema (onder een eigen kopje, want die stel je maar één keer in).
  4. **Waarschuwingen**: per kanaal drempels (bijv. koelvloeistof te heet, mengsel te arm onder vol gas, accuspanning te laag) die het scherm laten knipperen/rood maken; optioneel een buzzer-pin. Ondersteun ook bitmasks zoals het beveiligingssignaal `EPS_Ev_Msk` van de ME442 (de betekenis per bit staat in het commentaar in de DBC; toon die tekst bij een waarschuwing).
  5. **Update**: hiermee zet ik nieuwe code op het dashboard, zonder kabel en zonder het uit de auto te halen (zie "Updates en GitHub").
     - Huidige firmwareversie en builddatum tonen.
     - Een `.bin` uploaden vanaf de telefoon, met voortgangsbalk, en een duidelijke melding als het gelukt is of als hij is teruggevallen op de vorige versie.
     - Controle vóór het flashen: is het bestand echt firmware voor dit apparaat (juiste chip, geldig image), anders weigeren.
     - Als de ESP32 via het thuisnetwerk internet heeft: knop "Controleer op updates" die de nieuwste GitHub Release toont (versie + release notes) en met één tik installeert.
     - Instellingen en profielen blijven bij een update altijd behouden.
  6. **Systeem**: WiFi-instellingen, back-up/herstel van alle instellingen (als één bestand dat ik op mijn telefoon kan opslaan).
  7. **Geavanceerd** (vangnet, niet nodig bij normaal gebruik):
     - **CAN-sniffer**: ruwe frames (ID, DLC, data, frequentie per ID), met naast elk bekend bericht de gedecodeerde waarden;
     - **mapping aanpassen**: per logisch kanaal een ander signaal kiezen;
     - **overrides per signaal**: factor, offset, signed/unsigned, bytevolgorde, startbit, lengte, bericht-ID en eenheid corrigeren, met de originele DBC-waarde ernaast en een knop om terug te zetten;
     - **handmatig signaal toevoegen** dat niet in de DBC staat (zodat ook een ECU zonder DBC kan).

## Schermlayouts (slim opzetten, want er komen er later meer bij)
Begin met **twee simpele layouts**, maar bouw het zo dat nieuwe layouts later toevoegen alleen betekent: één nieuw bestand met de layout-code, verder niets. Die extra layouts maken we in een aparte opdracht.

- **Layout-systeem als registry**: elke layout is een klasse die een gemeenschappelijke interface implementeert en zichzelf registreert. Een layout beschrijft zichzelf met metadata:
  - id, naam en korte omschrijving;
  - zijn **slots**: hoeveel, wat voor soort (bijv. "groot getal", "klein getal", "balk", "status/waarschuwing") en een voorkeur voor welk logisch kanaal er standaard in komt;
  - welke schermvormen en -formaten hij ondersteunt (rechthoekig/rond, minimale resolutie);
  - eventuele eigen instellingen (bijv. "toon min/max", "balk-bereik"), als eenvoudig schema.
- De **web-interface haalt deze metadata op via de API** en bouwt de instellingen en het voorbeeld daaruit op. Een nieuwe layout verschijnt dus automatisch in de web-interface, zonder dat de webpagina aangepast hoeft te worden.
- **Gedeelde bouwstenen**: maak herbruikbare widgets (groot getal met label en eenheid, klein getal, horizontale balk, waarschuwingsbalk) die layouts combineren, zodat een nieuwe layout vooral uit het plaatsen van widgets bestaat.
- **Gemeenschappelijk gedrag, niet per layout**: waarschuwingen (knipperen/rood), "geen data"/stale-weergave (`--` als een waarde te oud is of ontbreekt), eenheden en decimalen worden door het systeem geregeld, zodat elke layout dat vanzelf goed doet.
- **Resolutie-onafhankelijk**: layouts rekenen in verhoudingen van de schermgrootte in plaats van vaste pixels, en kiezen fontgroottes zelf passend; zo werken ze op een 2,8"- en een 3,5"-scherm. Een layout die een schermvorm niet ondersteunt, wordt voor dat scherm niet aangeboden.
- **Alleen hertekenen wat verandert** (per widget, met dirty-flags) zodat het scherm vloeiend blijft zonder het hele scherm te verversen; RPM moet minstens ~20 keer per seconde kunnen updaten.
- Kanalen die in een layout gekozen zijn maar in het actieve profiel niet bestaan, tonen `--` in plaats van een fout.
- Ontwerp de opslag zo dat later meerdere layouts als **pagina's** achter elkaar gezet kunnen worden om tussen te wisselen (bijv. met een knop); implementeer dat wisselen nog niet, maar maak het datamodel er klaar voor.

De twee eerste layouts:
1. **"Eén groot + vier klein"**: bovenin één grote waarde (standaard RPM), daaronder vier kleinere waarden in een 2×2-raster (standaard koelvloeistof, AFR, accuspanning, olietemperatuur of IAT als die er niet is).
2. **"Raster"**: zes even grote vakken in een 2×3-raster (staand) of 3×2 (liggend), elk met label, waarde en eenheid. Bij minder aangezette waardes worden de vakken groter verdeeld.

## Updates en GitHub
- **OTA met rollback**: een nieuwe firmware markeert zichzelf pas als geldig nadat hij normaal is opgestart (en de webserver draait). Lukt dat niet, dan valt hij terug op de vorige versie.
- De update via de web-interface gaat altijd naar de **vrije OTA-partitie**; de draaiende versie wordt pas vervangen als de nieuwe bewezen werkt. Een mislukte of afgebroken upload (verbinding weg, telefoon op slot) mag het dashboard nooit onbruikbaar maken.
- **GitHub Actions**: bouw bij elke tag de firmware en zet de `.bin` bij een GitHub Release, met de versie in de bestandsnaam en release notes uit de commits. Zo kan ik op mijn telefoon de nieuwste `.bin` van GitHub downloaden en daarna via de Update-pagina uploaden.
- **Rechtstreeks van GitHub updaten**: als de ESP32 op het thuisnetwerk zit, haalt hij via de GitHub API de nieuwste release op en installeert hij die zelf (HTTPS met de ingebouwde certificaatbundel, redirects van GitHub volgen). Dit mag in fase 5; uploaden vanaf de telefoon moet er eerst zijn.
- Zorg dat ook een wijziging in het profielformaat of de instellingen een update overleeft: een nieuwe firmware migreert oude configs bij het opstarten.

## Testen
- Ik lever twee echte DBC's aan van de ME442: `ME1_3.dbc` en `ME1_4.dbc`. Zet ze in `test/fixtures/`. Ze verschillen alleen in berichten 0x306/0x307 (EGT_1 en de GPT-kanalen zijn verschoven, er is een klopteller bijgekomen); gebruik dat om de "DBC bijgewerkt, signaal anders gedefinieerd"-melding te testen. Let op de dingen die erin zitten: dezelfde signaalnaam in twee berichten, `[0|0]`-bereiken, commentaar over meerdere regels, en `EV_`-regels die de parser moet kunnen overslaan.
- Een PlatformIO-`native`-testomgeving met unittests voor de decoder (C++), en tests voor de DBC-parser en automatische koppeling (JS), met testvectoren voor big- en little-endian, signed, multiplex en extended ID's. Parser en decoder moeten voor dezelfde frames dezelfde waarden opleveren.
- Voeg ook publiek beschikbare DBC's of protocoldocumentatie van ECUMaster EMU en Haltech toe als test, als de licentie dat toelaat; anders zelf gemaakte testbestanden in hetzelfde formaat. De automatische koppeling moet voor alle drie de belangrijkste kanalen goed vinden.
- Een **simulatiemodus**: een tweede firmware-environment waarmee een tweede ESP32 nep-frames volgens een profiel uitzendt, zodat ik aan de keukentafel kan ontwikkelen zonder in de auto te zitten.
- Een **demomodus** op het dashboard zelf die zonder CAN nepwaarden toont, voor het testen van display en web-interface.

## Volgorde van werken
Stuur na elke fase een korte status en wacht op mijn akkoord voor je aan de volgende begint.
1. Projectopzet, taken, TWAI-ontvangst, ruwe frames naar serial; vaste weergave van RPM en koelvloeistoftemperatuur van de ME442 op het scherm (hardgecodeerd, alleen om de hardware te testen).
2. Profielformaat + generieke decoder + logische kanalen; ME442-profiel gemaakt uit `ME1_4.dbc`. Layout-registry met de gedeelde widgets en de twee eerste layouts (nog in te stellen via de config, de web-interface volgt in fase 3).
3. Web-interface (mobile-first): WiFi met captive portal, live-pagina, profielen, display-pagina (waardes aan/uit, layout kiezen en indelen op basis van de layout-metadata), waarschuwingsinstellingen, sniffer, en de Update-pagina met `.bin`-upload en rollback. Doe de OTA-upload hier al, zodat ik vanaf dit punt nieuwe versies zonder kabel kan installeren.
4. DBC-upload met automatische koppeling, plausibiliteitscheck, behoud van mapping bij opnieuw uploaden, en de geavanceerde overrides.
5. GitHub Actions-releases + rechtstreeks updaten vanaf GitHub via de knop "Controleer op updates".

## Begin met
Lees deze opdracht, stel eerst je vragen (in ieder geval: welke ESP32-variant, welk scherm en welke pinnen), en geef dan een kort plan met de mappenstructuur en het JSON-schema van een profiel voordat je code schrijft.
