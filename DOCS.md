# Dokumentacja Projektu: Symulacja Obsługi Koncertu (Temat 14)

Projekt z przedmiotu **Systemy Operacyjne** realizujący wieloprocesową symulację sprzedaży biletów, kontroli dostępu, obsługi szatni oraz przebiegu koncertu w środowisku wielozadaniowym (macOS oraz Linux).

---

## 1. Architektura Systemu

Aplikacja składa się z **7 niezależnych programów** (procesów) uruchamianych dynamicznie przez proces nadrzędny (`dyrektor`) za pomocą wywołań systemowych `fork()` oraz `execl()`. Rozwiązanie nie wykorzystuje żadnych zmiennych globalnych współdzielonych przez dziedziczenie pamięci po `fork()` — cała wymiana danych odbywa się wyłącznie poprzez mechanizmy **System V IPC** oraz **sygnały POSIX**.

### Wykaz procesów

| Proces | Liczba instancji | Rola w symulacji |
| :--- | :---: | :--- |
| **`dyrektor`** | `1` (nadrzędny) | Tworzy i usuwa zasoby IPC, powołuje procesy obsługi i klientów, steruje etapami koncertu (przedsprzedaż, ostatnie 24h, 3 gongi) oraz wysyła sygnały sterujące. |
| **`kasa`** | `1` | Obsługuje rezerwacje czasowe ($T_i$), sprzedaż bezpośrednią biletów oraz zwroty w przedsprzedaży (z 10% prowizją). |
| **`rezerwacja`** | `1` | Proces działający w tle; cyklicznie skanuje miejsca na sali i zwalnia nieopłacone rezerwacje po upływie czasu $T_i$. |
| **`posrednik`** | `1` | Prowadzi rynek wtórny: skupuje bilety od klientów w ostatnich 24h przed koncertem (prowizja 50%) i odsprzedaje je spóźnionym widzom (90% lub 110% ceny bazowej). |
| **`kontrola`** | `1` | Weryfikuje ważność i własność biletu przy wejściu do Foyer (śluzy akustycznej) oraz pilnuje limitu pojemności Foyer. |
| **`szatnia`** | `1` | Przyjmuje i wydaje odzież wierzchnią klientów za pomocą żetonów, zarządzając ograniczoną pulą wieszaków (`SEM_OFF_SZATNIA`). |
| **`klient`** | $K$ (wielu) | Symuluje pełny cykl życia widza: zakup/rezerwację biletu, ewentualny zwrot lub odsprzedaż, kontrolę przy wejściu, szatnię, reakcję na 3 gongi oraz ewakuację. |

---

## 2. Struktura Katalogów i Plików

```text
koncert/
├── CMakeLists.txt              # Główny plik budujący wszystkie 7 plików wykonywalnych
├── common/
│   ├── config.hpp              # Wspólne stałe, typy wyliczeniowe, struktura Sala i KasaKomunikat
│   ├── ipc.hpp                 # Interfejs zarządzania pamięcią dzieloną, semaforami i kolejkami
│   ├── ipc.cpp                 # Implementacja System V IPC (shmget, semget, msgget, semop)
│   ├── logger.hpp              # Interfejs synchronizowanego logowania zdarzeń
│   └── logger.cpp              # Zapis do symulacja.log (tekst) oraz symulacja_events.jsonl (JSONL)
└── src/
    ├── dyrektor.cpp            # Proces główny i nadzorca symulacji
    ├── kasa.cpp                # Obsługa kasowa biletów
    ├── rezerwacja.cpp          # Wygaszanie przeterminowanych rezerwacji Ti
    ├── posrednik.cpp           # Obrót wtórny biletami
    ├── kontrola.cpp            # Kontrola biletów na bramkach Foyer
    ├── szatnia.cpp             # Obsługa szatni i żetonów
    └── klient.cpp              # Logika zachowania pojedynczego widza
```

---

## 3. Mechanizmy Synchronizacji i Komunikacji (System V IPC)

Zastosowanie klasycznego interfejsu **System V IPC** (`ftok`, `shmget`, `semget`, `msgget`) gwarantuje identyczne zachowanie kodu zarówno na **macOS (jądro XNU)**, jak i na **Linuksie** (gdzie nazwane semafory i kolejki POSIX różnią się implementacją w jądrze).

### 3.1. Pamięć Dzielona (`struct Sala`)
Segment pamięci dzielonej przechowuje stan całej sali widowiskowej w postaci struktur o stałym rozmiarze (POD — *Plain Old Data*, bez dynamicznych kontenerów STL):

* **Konfiguracja miejsc:** $N = P + B + 10 \cdot L$ (domyślnie `120` miejsc na parterze w 12 rzędach, `50` na balkonach oraz `10` lóż po `4` miejsca = `210` miejsc).
* **Tablica foteli (`Miejsce miejsca[MAX_MIEJSC_LIMIT]`):** Każdy element przechowuje strefę (`MIEJSCE_PARTER`, `MIEJSCE_BALKON`, `MIEJSCE_LOZA`), numer miejsca, status (`MIEJSCE_WOLNE`, `MIEJSCE_ZAREZERWOWANE`, `MIEJSCE_SPRZEDANE`), `pid_klienta` będącego aktualnym właścicielem biletu oraz znacznik czasu `czas_rezerwacji`.
* **Flagi sterujące (`volatile sig_atomic_t`):** `kasa_otwarta`, `szatnia_otwarta`, `ewakuacja` oraz aktualny `etap` koncertu (`ETAP_PRZEDSPRZEDAZ`, `ETAP_OSTATNIE_24H`, `ETAP_GONG_1`, `ETAP_GONG_2`, `ETAP_GONG_3`, `ETAP_KONIEC`).

### 3.2. Tablica Semaforów i Blokowanie Drobnoziarniste
Zamiast pojedynczego muteksu blokującego całą salę przy każdej operacji, system alokuje **jedną tablicę semaforów** o rozmiarze `pojemnosc_calkowita + 4`:

| Zakres indeksów (`sem_num`) | Symbol / Przeznaczenie | Wartość pocz. | Opis działania |
| :--- | :--- | :---: | :--- |
| `0` ... `pojemnosc - 1` | Muteksy pojedynczych foteli | `1` | **Blokowanie drobnoziarniste** — proces blokuje wyłącznie konkretny fotel `i` podczas rezerwacji, opłaty, zwrotu lub wygaszania po czasie $T_i$. |
| `pojemnosc + 0` | `SEM_OFF_STAN_SALI` | `1` | Chroni globalne liczniki (`wolne_miejsca`, `osoby_w_foyer`, `osoby_na_sali`). |
| `pojemnosc + 1` | `SEM_OFF_LOGGER` | `1` | Zapewnia atomowy zapis linii tekstu i JSON do plików logów przez wiele procesów naraz. |
| `pojemnosc + 2` | `SEM_OFF_SZATNIA` | `100` | Semafor zliczający wolne wieszaki w szatni. |
| `pojemnosc + 3` | `SEM_OFF_FOYER` | `pojemnosc` | Semafor zliczający wolne miejsca w Foyer (maksymalna pojemność śluzy). |

> **Zapobieganie zakleszczeniom (Deadlock Prevention):** Wszystkie procesy przestrzegają ścisłej hierarchii pozyskiwania blokad: najpierw opuszczany jest semafor pojedynczego fotela `i`, a dopiero wewnątrz tej sekcji (jeśli to konieczne) semafor `SEM_OFF_STAN_SALI`.

### 3.3. Kolejka Komunikatów (`struct KasaKomunikat`)
Wymiana żądań i odpowiedzi między klientami a procesami usługowymi odbywa się przez jedną kolejkę komunikatów System V z multipleksowaniem po polu `mtype`:

* **Kierowanie żądań do usług (`mtype` stałe):**
  * `MSG_REQ_KASA` (`1`) — zapytania do kasy biletowej,
  * `MSG_REQ_POSREDNIK` (`2`) — zapytania do pośrednika,
  * `MSG_REQ_KONTROLA` (`3`) — prośba o weryfikację biletu przy wejściu do Foyer,
  * `MSG_REQ_SZATNIA` (`4`) — oddanie (`OP_REZERWACJA`) lub odbiór (`OP_ZWROT`) odzieży w szatni.
* **Kierowanie odpowiedzi do klienta (`mtype = pid_klienta`):** Proces usługowy wpisuje w pole `mtype` odpowiedzi numer PID nadawcy. Dzięki temu każdy proces `klient` odbiera z kolejki wyłącznie komunikaty zaadresowane bezpośrednio do siebie (`msgrcv(..., getpid(), 0)`).

---

## 4. Obsługa Sygnałów i Harmonogram Wydarzenia

Proces `dyrektor` steruje przebiegiem symulacji oraz reaguje na sygnały zewnętrzne za pomocą interfejsu `sigaction` (bez flagi `SA_RESTART`, co pozwala natychmiast przerywać wywołania blokujące `sleep()`, `msgrcv()` i `semop()`):

* **Sygnał 1 (`SIGUSR1`):** Zamknięcie lub otwarcie kasy biletowej (`kasa_otwarta`).
* **Sygnał 2 (`SIGUSR2`):** Zamknięcie lub otwarcie szatni (`szatnia_otwarta`).
* **Sygnał 3 (`SIG_DYREKTOR_3` — `SIGRTMIN` na Linuxie / `SIGURG` na macOS):** Natychmiastowa **ewakuacja** sali (`ewakuacja = 1`). Klienci opuszczają salę i Foyer, procesy usługowe kończą pracę, a po opróżnieniu budynku `dyrektor` zwalnia wszystkie zasoby IPC (`IPC_RMID`).
* **Przebieg koncertu (Trzy gongi):**
  1. **I Gong (`ETAP_GONG_1`):** Otwarcie drzwi na salę — wchodzi ~90% publiczności zgromadzonej w Foyer.
  2. **II Gong (`ETAP_GONG_2`):** Ostatnie wezwanie — wchodzi ~9.9% spóźnionych widzów.
  3. **III Gong (`ETAP_GONG_3`):** Zamknięcie drzwi na salę — spóźnieni widzowie (~0.1%) nie zostają wpuszczeni i opuszczają budynek.

---

## 5. Kompilacja i Uruchomienie

### Wymagania
* Kompilator wspierający standard **C++20** (`clang++` na macOS lub `g++` na Linuxie),
* **CMake** w wersji $\ge 3.22$.

### Budowanie projektu
```bash
./build.sh
```
Po skompilowaniu w katalogu `build/` powstaje 7 plików wykonywalnych: `dyrektor`, `kasa`, `rezerwacja`, `posrednik`, `kontrola`, `szatnia`, `klient`.

### Uruchomienie symulacji
Symulację uruchamia się zawsze z poziomu katalogu `build/` (aby ścieżki `./kasa`, `./klient` itd. w `execl()` wskazywały na właściwe pliki binarne):

```bash
./run.sh [liczba_miejsc_parter] [liczba_miejsc_balkon] [czas_rezerwacji_Ti]
```

Przykładowe uruchomienie z domyślnymi parametrami (`120` miejsc parter, `50` miejsc balkon, `5` sekund na opłacenie rezerwacji):
```bash
./run.sh 120 50 5
```

### Weryfikacja czystości zasobów IPC po zakończeniu
```bash
ipcs -a
```
Po poprawnym zakończeniu symulacji (lub po wysłaniu sygnału ewakuacji) tablice pamięci dzielonej, semaforów i kolejek komunikatów utworzone przez program powinny być puste.

---

## 6. Format Logów i Integracja z TUI (Rust / `ratatui`)

Moduł `logger` zapisuje każde zdarzenie w dwóch formatach jednocześnie:

1. **`symulacja.log`** — czytelny dla człowieka dziennik tekstowy:
   ```text
   [19:30:12] [KASA PID=4821] [TRANSAKCJA] Klient PID=4835 op=0 miejsce=14
   ```
2. **`symulacja_events.jsonl`** — strumień zdarzeń w formacie **JSON Lines** (jeden obiekt JSON na linię), przeznaczony do podpięcia zewnętrznego interfejsu terminalowego (TUI) napisanego w języku Rust (`ratatui` + `serde_json`):
   ```json
   {"ts":"19:30:12","role":"KASA","pid":4821,"event":"TRANSAKCJA","msg":"Klient PID=4835 op=0 miejsce=14","free":209,"hall":0}
   ```