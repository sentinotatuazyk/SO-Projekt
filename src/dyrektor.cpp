#include "common/ipc.hpp"
#include "common/logger.hpp"
#include <iostream>
#include <vector>
#include <cstdlib>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/resource.h>

static volatile sig_atomic_t g_sig1 = 0;
static volatile sig_atomic_t g_sig2 = 0;
static volatile sig_atomic_t g_sig3 = 0;

void handler_sygnalow(int sig) {
    if (sig == SIGUSR1) g_sig1 = 1;
    else if (sig == SIGUSR2) g_sig2 = 1;
    else if (sig == SIG_DYREKTOR_3 || sig == SIGINT || sig == SIGTERM) g_sig3 = 1;
}

static pid_t uruchom_proces(const char* sciezka, const char* nazwa) {
    pid_t pid = fork();
    if (pid == -1) {
        perror("Blad fork");
        return -1;
    }
    if (pid == 0) {
        execl(sciezka, nazwa, nullptr);
        perror("Blad execl");
        _exit(EXIT_FAILURE);
    }
    return pid;
}

int main(int argc, char* argv[]) {
    // Walidacja argumentów wejściowych (wymaganie 4.1.b)
    int parter = (argc > 1) ? std::atoi(argv[1]) : DOMYSLNY_PARTER;
    int balkony = (argc > 2) ? std::atoi(argv[2]) : DOMYSLNY_BALKON;
    int liczba_klientow = (argc > 3) ? std::atoi(argv[3]) : 30;

    if (parter <= 0 || parter % 12 != 0 || balkony < 0 ||
        (parter + balkony + DOMYSLNE_LOZE) > MAX_MIEJSC_LIMIT) {
        std::cerr << "Blad danych: parter musi byc dodatni i podzielny przez 12, a suma miejsc <= "
                  << MAX_MIEJSC_LIMIT << "\n";
        return EXIT_FAILURE;
    }

    struct rlimit rl{};
    if (getrlimit(RLIMIT_NPROC, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY) {
        if (liczba_klientow <= 0 || static_cast<rlim_t>(liczba_klientow + 20) >= rl.rlim_cur) {
            std::cerr << "Blad danych: niepoprawna liczba klientow wzgledem limitu procesow RLIMIT_NPROC ("
                      << rl.rlim_cur << ")\n";
            return EXIT_FAILURE;
        }
    }

    // Czyszczenie starych plików logów przed startem symulacji
    std::remove("symulacja.log");
    std::remove("symulacja_events.jsonl");

    IpcHandles ipc{};
    if (!stworz_ipc(ipc, parter, balkony, 100, 5)) {
        return EXIT_FAILURE;
    }

    struct sigaction sa{};
    sa.sa_handler = handler_sygnalow;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGUSR1, &sa, nullptr) == -1 ||
        sigaction(SIGUSR2, &sa, nullptr) == -1 ||
        sigaction(SIG_DYREKTOR_3, &sa, nullptr) == -1 ||
        sigaction(SIGINT, &sa, nullptr) == -1 ||
        sigaction(SIGTERM, &sa, nullptr) == -1) {
        perror("Blad sigaction");
        usun_ipc(ipc);
        return EXIT_FAILURE;
    }

    loguj_zdarzenie(ipc, "DYREKTOR", "START", "Sala otwarta. PID dyrektora=" + std::to_string(getpid()));

    // Uruchomienie procesów obsługi
    std::vector<pid_t> obsluga;
    const char* binaria[] = {"./kasa", "./rezerwacja", "./posrednik", "./kontrola", "./szatnia"};
    const char* nazwy[]   = {"kasa", "rezerwacja", "posrednik", "kontrola", "szatnia"};
    for (int i = 0; i < 5; ++i) {
        pid_t p = uruchom_proces(binaria[i], nazwy[i]);
        if (p == -1) {
            g_sig3 = 1;
            break;
        }
        obsluga.push_back(p);
    }

    // Harmonogram koncertu (możesz też wysyłać sygnały z zewnątrz przez kill -USR1 <PID>)
    int kroki = 0;
    while (!g_sig3 && kroki < 25) {
        sleep(1);
        if (g_sig1) {
            g_sig1 = 0;
            ipc.sala->kasa_otwarta = 0;
            loguj_zdarzenie(ipc, "DYREKTOR", "SYGNAL_1", "Kasa przestaje sprzedawac bilety.");
        }
        if (g_sig2) {
            g_sig2 = 0;
            ipc.sala->szatnia_otwarta = 0;
            loguj_zdarzenie(ipc, "DYREKTOR", "SYGNAL_2", "Szatnia przestaje przyjmowac odziez.");
        }

        // Generowanie klientów w pierwszych sekundach symulacji
        if (kroki < liczba_klientow) {
            uruchom_proces("./klient", "klient");
        }

        // Zmiana etapów koncertu
        if (kroki == 5) {
            ipc.sala->etap = ETAP_OSTATNIE_24H;
            loguj_zdarzenie(ipc, "DYREKTOR", "ETAP_24H", "Mniej niz 24h do koncertu - zwroty tylko u posrednika.");
        } else if (kroki == 10) {
            ipc.sala->etap = ETAP_GONG_1;
            loguj_zdarzenie(ipc, "DYREKTOR", "GONG_1", "Pierwszy gong! Publicznosc kieruje sie na sale.");
        } else if (kroki == 15) {
            ipc.sala->etap = ETAP_GONG_2;
            loguj_zdarzenie(ipc, "DYREKTOR", "GONG_2", "Drugi gong! Zamykanie pierwszych drzwi.");
        } else if (kroki == 18) {
            ipc.sala->etap = ETAP_GONG_3;
            loguj_zdarzenie(ipc, "DYREKTOR", "GONG_3", "Trzeci gong! Start koncertu, drzwi zamkniete.");
        }
        ++kroki;
    }

    if (g_sig3) {
        ipc.sala->ewakuacja = 1;
        loguj_zdarzenie(ipc, "DYREKTOR", "SYGNAL_3", "EWAKUACJA! Wszyscy opuszczaja budynek.");
    } else {
        ipc.sala->etap = ETAP_KONIEC;
        loguj_zdarzenie(ipc, "DYREKTOR", "KONIEC", "Koncert zakonczony.");
    }

    // Zakończenie procesów obsługi i zebranie wszystkich procesów potomnych (zero zombie)
    for (pid_t p : obsluga) {
        kill(p, SIGTERM);
    }
    while (wait(nullptr) > 0 || errno == EINTR) {}

    usun_ipc(ipc);
    return EXIT_SUCCESS;
}
