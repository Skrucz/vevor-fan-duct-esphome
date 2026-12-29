# Sterownik wentylatora kanałowego VEVOR w Home Assistant

Wersja angielska: [README.md](README.md)

Moduł ESP8266 z ESPHome zajmuje miejsce niewlutowanego modułu Wi-Fi na płytce sterownika wentylatora kanałowego VEVOR i rozmawia z MCU sterownika po UART (protokół Tuya MCU, 9600 8N1).

<p align="center">
  <img src="docs/images/module-on-pcb.jpg" alt="Moduł ESP8266 wlutowany w płytkę sterownika" width="62%">
  <img src="docs/images/home-assistant.png" alt="Strona urządzenia w Home Assistancie" width="35%">
</p>

## Co robi

- **Normalna praca:** sterownik działa według własnej automatyki; Home Assistant (HA) pokazuje stan i zmienia nastawy.
- **Przejęcie sterowania (przełącznik „HA control”):** HA ustawia obroty bezpośrednio, np. na podstawie czujnika CO2. Przejęcie zaczyna się od bieżących obrotów (w czasie alarmu od zadanych), więc najpierw włącz sterowanie, a potem ustaw obroty. Zmiana trybu lub obrotów na panelu jest cofana po około 5 s. Wyłączenie przełącznika przywraca poprzednie obroty i tryb.
- **Utrata HA:** po 5 minutach bez HA przejęcie się kończy i wracają poprzednie ustawienia (patrz [Ograniczenia](#ograniczenia)).
- **Alarm:** wyzwolony alarm (zaobserwowano tylko alarm niskiej wilgotności) rozkręca wentylator do 10 i ma pierwszeństwo przed przejęciem. Zmierzono to po porcie szeregowym przed montażem, nie w czasie przejęcia przez ESP.
- **Wybranie w HA innego trybu** (niż ON) w czasie przejęcia kończy je: wracają zapisane obroty i ustawiany jest wybrany tryb.

## OSTRZEŻENIE: nigdy nie uruchamiaj `stm8flash -u` ani `stm8flash -w`

MCU sterownika (STM8S105K6) ma zabezpieczenie przed odczytem. **Zdjęcie zabezpieczenia kasuje fabryczny firmware, a jego kopii nie ma.** Sterownik byłby trwale martwy. ESP nie potrzebuje niczego ze złącza SWIM.

## Podłączenie

Przed lutowaniem i przełączaniem przewodów odłącz sterownik od sieci.

Moduł trafia na puste pola po module Wi-Fi. Przed lutowaniem sprawdź omomierzem każde pole, bo warianty modułów się różnią. Na zmierzonej płytce:

| Pole modułu | Sterownik |
|---|---|
| TXD0 (GPIO1) | pin 31 MCU (RXD) |
| RXD0 (GPIO3) | pin 30 MCU (TXD) |
| VCC | pin 7 MCU (3,3 V) |
| GND | pin 4 MCU (GND) |

**PCB ma poprowadzone tylko VCC, GND, RXD i TXD**, więc rezystory potrzebne do startu muszą być na samym module (zalecana wartość 10 kΩ):

| Rezystor | Potrzeba |
|---|---|
| EN do 3V3 | wymagany |
| GPIO15 do GND | wymagany |
| GPIO0 do 3V3 | zalecany |
| GPIO2 do 3V3 | zalecany |

W zbudowanym urządzeniu wlutowane są tylko rezystory na EN i GPIO15 i to wystarczyło. Na stole używany był też rezystor 10 kΩ podciągający GPIO2.

Nic innego nie może sterować liniami UART: przed montażem modułu odłącz od nich konwerter USB-UART.

Na zasilaniu dodany jest kondensator 220 uF / 35 V. Napięcia 3,3 V z zamontowanym modułem nie zmierzono.

## Pierwsze wgranie

Wgraj firmware **przed wlutowaniem modułu**, zasilając go z zasilacza 3,3 V o wydajności co najmniej 500 mA, **nie z regulatora konwertera USB**. Używaj tylko jednego źródła 3,3 V naraz: przy zewnętrznym zasilaczu nie podłączaj pinu 3,3 V konwertera i nigdy nie zasilaj z drugiego źródła modułu wlutowanego w włączony sterownik.

Połączenia do wgrywania:

| Moduł | Podłącz do |
|---|---|
| TXD0 (GPIO1) | RX konwertera |
| RXD0 (GPIO3) | TX konwertera |
| GND | GND konwertera i zasilacza |
| VCC | 3,3 V zasilacza |
| EN | 3V3 |
| GPIO15 | GND |
| GPIO0 | GND (wejście do bootloadera) |
| GPIO2 | 3V3 przez 10 kΩ (użyty na stole) |

Konwerter USB musi pracować z logiką 3,3 V.

```sh
cp secrets.example.yaml secrets.yaml   # potem wpisz własne wartości
./esphome.sh compile vevor-fan.yaml
uvx esptool --port /dev/ttyUSB0 write_flash 0x0 .esphome/build/vevor-fan/.pioenvs/vevor-fan/firmware.bin
```

Potem odłącz GPIO0 od GND, zrestartuj, sprawdź, że urządzenie pojawia się w HA, i **przed lutowaniem sprawdź jedną aktualizację OTA**.

Kompilacja zakłada 1 MB pamięci flash (`esp01_1m`). Przy 1 MB obraz musi być mniejszy niż 500 000 bajtów, inaczej OTA się nie zmieści.

## Aktualizacje przez OTA

```sh
./esphome.sh run vevor-fan.yaml --device <adres urządzenia>
./esphome.sh logs vevor-fan.yaml --device <adres urządzenia>
```

`esphome.sh` uruchamia w Dockerze ustaloną wersję ESPHome.

Przed aktualizacją OTA, która zmienia konfigurację, wyłącz „HA control”: zapisany stan przejęcia może przepaść.

## Encje

| Encja | Typ | Uwagi |
|---|---|---|
| Mode | select | ON, OFF, TIMER, AUTO, ALARM SETTING |
| Target speed | number | 0-10 |
| Current speed | sensor | 0-10 |
| Temperature | sensor | °C |
| Humidity | sensor | % |
| Time remaining | sensor | s; nieznany, dopóki nie włączono trybu TIMER |
| AUTO temperature high limit, AUTO temperature low limit, ALARM temperature high limit, ALARM temperature low limit | number | °C, od -9 do 90 |
| AUTO humidity high limit, AUTO humidity low limit, ALARM humidity high limit, ALARM humidity low limit | number | %, od 0 do 100 |
| AUTO/ALARM temperature/humidity high/low limit enabled | switch | 8 przełączników |
| Alarm active | binary sensor | DP 105 ≠ 0; zaobserwowano tylko alarm niskiej wilgotności |
| HA control | switch | przejęcie sterowania |
| Takeover end reason | text sensor | `HA`, `connection lost`, `-` |
| Panel mode change | event (`changed`) | zmiana trybu na panelu poza przejęciem |
| Unknown DP 1, 101, 114, 124, 125, 126 | sensor | diagnostyczne, domyślnie wyłączone |

## Blueprinty HA

Skopiuj pliki do `blueprints/automation/` w konfiguracji HA i utwórz z nich automatyzacje. **Nie były testowane w HA.**

- [`ha/vevor_co2.yaml`](ha/vevor_co2.yaml): wentylacja według CO2. Od 800 ppm przejmuje sterowanie i liniowo podnosi obroty od 2 do 10 przy 1400 ppm. Wyłącza przejęcie poniżej dolnego progu pomniejszonego o histerezę (domyślnie 750 ppm) albo gdy czujnik jest niedostępny przez 10 minut. Przez wyzwalanie co minutę i 2-minutową pauzę zmiany obrotów następują w praktyce co około 3 minuty. Aby sterować ręcznie, wyłącz automatyzację, a potem wyłącz „HA control”.
- [`ha/vevor_panel.yaml`](ha/vevor_panel.yaml): powiadomienie o zmianie trybu na panelu.

## Ograniczenia

- **Nagła utrata HA** (zanik zasilania, awaria sieci): keepalive API potrzebuje około 150 s, żeby to zauważyć, więc przywracanie może zacząć się po około 450 s. Czas 300 s dotyczy poprawnego rozłączenia. Przypadku nagłej utraty nie testowano.
- **Każdy klient API subskrybujący stany liczy się jako HA.** `esphome logs` musi działać z wyłączonymi stanami, tak jak ustawia to `esphome.sh` (`ESPHOME_LOG_STATES=false`); poza nim użyj `logs --no-states`. Okno logów w panelu ESPHome też może liczyć się jako HA.
- **Powrót po 5 minutach obejmuje tylko utratę połączenia z HA,** a nie wyłączoną, usuniętą czy niedziałającą automatyzację: przejęcie zostaje wtedy na ostatnich obrotach.
- **Blueprint CO2 wyłącza też przejęcie włączone ręcznie,** gdy CO2 jest poniżej jego progu wyłączenia (domyślnie 750 ppm).
- **Nie sprawdzono na urządzeniu:** zapisu z HA progów temperatury, progów wilgotności i włączników progów (po porcie szeregowym zapisano tylko DP 106 i 113) ani przejęcia z trybu TIMER.
- **Jeśli ESP trwale padnie w czasie przejęcia,** wentylator zostaje na ostatnich obrotach w trybie ON. W czasie przejęcia panelem nie da się zatrzymać wentylatora na stałe: wyłącz „HA control” albo zasilanie.
- **Alarm nadpisuje obroty** ustawione z HA. Zaobserwowano tylko alarm niskiej wilgotności, w trybie ON, nie w AUTO; zmierzono go po porcie szeregowym przed montażem, nie w czasie przejęcia przez ESP.
- **OUT1 i OUT2 pracują z tymi samymi obrotami.** To prawdopodobnie wyjścia równoległe; nie zmierzono tego.
- **Progi temperatury w HA mają zakres od -9 do 90 °C,** a panel w °C pozwala na 100.
- Przy ekranie w °C sterownik raportuje progi temperatury o 18 °F za wysoko. ESP to koryguje; regułę zapisu zmierzono tylko na górnym progu AUTO.
- **Logi są dostępne tylko przez Wi-Fi:** UART0 należy do sterownika.

## Sprawdzone na urządzeniu

Przejęcie i powrót z trybów ON, AUTO i OFF, cofanie zmian z panelu, utrata połączenia z HA (powrót po 300 s) i restart ESP w czasie przejęcia. Blueprinty i zapis progów z HA nie były testowane.

## Więcej

- [Protokół sterownika i mapa DP](docs/protocol.md) (po angielsku)
- Testy logiki przejęcia na komputerze: `bash tests/run.sh`

## Zastrzeżenie

To przeróbka urządzenia zasilanego z sieci i oznacza utratę gwarancji. Robisz to na własną odpowiedzialność i tylko przy wyjętej wtyczce.

## Licencja

[MIT](LICENSE)
