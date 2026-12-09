#pragma once

#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/msg.h>
#include <csignal>
#include <ctime>
#include <unistd.h>


#if defined(__linux__)
union semun {
    int val;
    struct semid_ds* buf;
    unsigned short* array;
    struct seminfo* __buf;
};
#endif

// Mapowanie Sygnału 3 przenośne między macOS a Linuxem (można też użyć SIGHUP/SIGTERM)
#if defined(__APPLE__)
    constexpr int SIG_DYREKTOR_3 = SIGURG;
#elif defined(__linux__)
    constexpr int SIG_DYREKTOR_3 = SIGRTMIN;
#else
    #error "Nieobslugiwany system operacyjny"
#endif

constexpr int DOMYSLNY_PARTER   = 120;   // 12 rzędów x 10 miejsc
constexpr int DOMYSLNY_BALKON   = 50;
constexpr int LICZBA_LOZ        = 10;
constexpr int MIEJSCA_W_LOZY    = 4;
constexpr int DOMYSLNE_LOZE     = LICZBA_LOZ * MIEJSCA_W_LOZY; // 40
constexpr int MAX_MIEJSC_LIMIT  = 500;  // Górny limit walidacji danych wejściowych
constexpr size_t ILOSC_KLIENTOW = 100;

constexpr double CENA_BAZOWA_BILETU = 100.00;

// Indeksy semaforów systemowych (na końcu zestawu, za semaforami poszczególnych foteli)
enum SemIndexOffset {
    SEM_OFF_STAN_SALI = 0,   // Ochrona liczników ogólnych i stanu koncertu
    SEM_OFF_LOGGER    = 1,   // Wyłączny zapis do pliku logów
    SEM_OFF_SZATNIA   = 2,   // Licznik pojemności szatni
    SEM_OFF_FOYER     = 3,   // Licznik pojemności Foyer
    LICZBA_SEM_SYS    = 4
};

enum EtapKoncertu {
    ETAP_PRZEDSPRZEDAZ = 0,  // > 24h przed koncertem (możliwy zwrot w kasie -10%)
    ETAP_OSTATNIE_24H  = 1,  // < 24h przed koncertem (odsprzedaż tylko u pośrednika -50%)
    ETAP_GONG_1        = 2,  // ~10-15 min przed: wchodzenie na salę, pośrednik -10%
    ETAP_GONG_2        = 3,  // ~5 min przed: ostatnie wezwanie, pośrednik -40%
    ETAP_GONG_3        = 4,  // Start koncertu: drzwi zamknięte, pośrednik rozdaje za darmo
    ETAP_KONIEC        = 5   // Koniec koncertu
};

enum TypMiejsca { MIEJSCE_PARTER = 0, MIEJSCE_BALKON = 1, MIEJSCE_LOZA = 2 ,BRAK = 3}; //BRAK JEST DLA BRAKU PREFERENCJI PRZY ZAKUPIE OD POSREDNIKA
enum StatusMiejsca { MIEJSCE_WOLNE = 0, MIEJSCE_ZAREZERWOWANE = 1, MIEJSCE_SPRZEDANE = 2 };

struct Miejsce {
    TypMiejsca typ;
    int numer;
    int nr_lozy;
    StatusMiejsca status;
    pid_t pid_klienta;
    time_t czas_rezerwacji;
};

struct Sala {
    int parter_miejsca;
    int balkony_miejsca;
    int loze_miejsca;
    int pojemnosc_calkowita;
    int wolne_miejsca;
    int osoby_na_sali;
    int osoby_w_foyer;
    int czas_rezerwacji_ti; // Timeout rezerwacji w sekundach (symulacyjny)

    volatile sig_atomic_t kasa_otwarta;
    volatile sig_atomic_t szatnia_otwarta;
    volatile sig_atomic_t ewakuacja;
    volatile sig_atomic_t etap;

    Miejsce miejsca[MAX_MIEJSC_LIMIT];
};

constexpr long MSG_REQ_KASA      = 1;
constexpr long MSG_REQ_POSREDNIK = 2;
constexpr long MSG_REQ_KONTROLA  = 3;
constexpr long MSG_REQ_SZATNIA   = 4;

enum OperacjaKasy {
    OP_REZERWACJA = 1,
    OP_OPLATA     = 2,
    OP_ZWROT      = 3
};

struct KasaKomunikat {
    long mtype;
    pid_t pid_klienta;
    OperacjaKasy operacja;
    TypMiejsca preferencja;
    int idx_miejsca;
    bool oplacone;
    bool sukces;
    double kwota;
};
