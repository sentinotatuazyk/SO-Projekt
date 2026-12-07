# Dokumentacja Projektu: System Zarządzania Salą Koncertową (SO-Projekt)

## Wprowadzenie
Projekt jest wieloprocesowym systemem napisanym w języku C++, który symuluje obsługę sali koncertowej. System wykorzystuje mechanizmy **System V IPC** (Shared Memory, Semaphores, Message Queues) do zapewnienia komunikacji między różnymi rolami (procesami), takimi jak Dyrekcja, Kasa, Klient, Pośrednik, Kontrola i Szatnia.

## Architektura Systemu
System opiera się na modelu **Shared State** (współdzielony stan) oraz **Message Passing** (wymiana komunikatów).

### Główne komponenty:
1.  **Sala (Shared Memory):** Wspólna struktura danych przechowująca stan wszystkich miejsc, liczbę wolnych miejsc, oraz flagi operacyjne (np. czy kasa jest otwarta).
2.  **IPC (System V):**
    *   **Shared Memory (SHM):** Przechowuje strukturę `Sala`.
    *   **Semafory (SEM):** Służą do synchronizacji dostępu do danych (blokowanie pojedynczych foteli, ochrona logów, liczników).
    *   **Kolejki komunikatów (MSG):** Służą do asynchronicznej komunikacji między procesami (np. prośby do Kasy).

---

## Opis Komponentów i Funkcji

### 1. Dyrekcja (`src/dyrektor.cpp`)
Proces odpowiedzialny za koordynację całej symulacji.
- **Funkcje:**
    - `uruchom_proces()`: Pomocnicza funkcja do uruchamiania procesów potomnych (Kasa, Rezerwacja, Pośrednik itd.).
    - `handler_sygnalow()`: Obsługuje sygnały zewnętrzne (`SIGUSR1`, `SIGUSR2`, `SIG_DYREKTOR_3`, `SIGINT`, `SIGTERM`), które zmieniają stan systemu (np. zamykanie kasy).
- **Odpowiedzialność:**
    - Inicjalizacja wszystkich zasobów IPC.
    - Zarządzanie etapami koncertu (np. zmiany etapów w czasie rzeczywistym).
    - Automatyczne generowanie klientów w początkowej fazie symulacji.
    - Zarządzanie cyklem życia procesów usługowych.

### 2. Kasa (`src/kasa.cpp`)
Proces odpowiedzialny za sprzedaż biletów i zarządzanie rezerwacjami.
- **Funkcje:**
    - `obsluz_rezerwacje()`: Główna logika obsługi komunikatów z Kasy.
- **Operacje obsługiwane przez Kasę:**
    - `OP_REZERWACJA`: Rezerwuje wolne miejsce w podanej strefie (Parter, Balkon, Loża).
    - `OP_OPLATA`: Przekształca rezerwację w sprzedany bilet.
    - `OP_ZWROT`: Umożliwia zwrot biletu (tylko przed koncertem).
- **Mechanizm blokowania:** Kasa stosuje **drobnoziarniste blokowanie** (fine-grained locking) – blokuje tylko konkretny fotel, aby nie blokować całej sali podczas operacji.

### 3. Klient (`src/klient.cpp`)
Symuluje zachowanie pojedynczego użytkownika.
- **Funkcje:**
    - `pakiet_zakupu()`: Konstruuje strukturę komunikatu `KasaKomunikat` z losowymi danymi.
- **Zachowanie:** Wybiera losowe miejsce i próbuje dokonać zakupu w ramach dostępnych parametrów.

### 4. Wspólne moduły (`src/common/`)

#### `ipc.hpp / ipc.cpp`
Warstwa abstrakcji dla systemu IPC.
- **Funkcje:**
    - `stworz_ipc()`: Inicjalizuje pamięć współdzieloną, semafory i kolejki komunikatów z odpowiednimi uprawnieniami (0600).
    - `podlacz_ipc()`: Pozwala procesom potomnym dołączyć się do istniejących zasobów.
    - `odlacz_ipc()`: Bezpieczne odłączenie procesu od pamięci współdzielonej.
    - `usun_ipc()`: Całkowite usuwanie zasobów z systemu (wywoływane przez Dyrekcję).
    - `sem_opusc()` / `sem_podnies()`: Wrappery dla operacji na semaforach z obsługą błędów `EINTR`.

#### `logger.cpp / logger.hpp`
System logowania zdarzeń.
- **Funkcje:**
    - `loguj_zdarzenie()`: Zapisuje zdarzenie w dwóch formatach:
        1.  Standardowy raport tekstowy (`symulacja.log`).
        2.  Strumień JSON Lines (`symulacja_events.jsonl`) – przygotowany pod przyszłe integracje z interfejsem użytkownika (TUI).

#### `config.hpp`
Centralny punkt definicji stałych i struktur.
- **Stałe:** `DOMYSLNY_PARTER`, `DOMYSLNY_BALKON`, `MAX_MIEJSC_LIMIT`.
- **Struktury:** `Miejsce`, `Sala`, `KasaKomunikat`.
- **Enzymy:** `EtapKoncertu`, `TypMiejsca`, `StatusMiejsca`.

---

## Techniczne szczegóły implementacji

### Synchronizacja (Semafory)
System wykorzystuje dwa typy semaforów:
1.  **Semafory Globalne:** Ochrona globalnych liczników (np. `SEM_OFF_STAN_SALI`).
2.  **Semafory Jednostkowe:** Każde miejsce w sali posiada własny semafor, który zapewnia atomowość operacji na konkretnym fotelu.

### Komunikacja (Message Queues)
Komunikaty są przesyłane przez kolejkę System V. Każdy komunikat posiada `mtype`, co pozwala na selektywne odbieranie komunikatów przez konkretne procesy (np. Kasa nasłuchuje tylko na `MSG_REQ_KASA`).

### Obsługa systemowa
- **Sygnatury:** System wykorzystuje sygnały procesowe do komunikacji między procesami w czasie rzeczywistym (np. sygnały zmiany etapów koncertu).
- **Bezpieczeństwo:** Wszystkie zasoby IPC są tworzone z restrykcyjnymi uprawnieniami do odczytu/zapisu tylko dla właściciela procesu (0600).

## Struktura Projektu
- `src/common/`: Wspólne biblioteki (IPC, Logger, Konfiguracja).
- `src/`: Główna logika procesów (Dyrekcja, Kasa, Klient itd.).
- `rust_lib/`: Biblioteka w języku Rust (planowana do obsługi logiki biznesowej lub analizy danych).
- `build.sh` / `run.sh`: Skrypty automatyzujące budowanie i uruchamianie symulacji.
