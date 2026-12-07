#pragma once
#include "config.hpp"

struct IpcHandles {
    int shm_id = -1;
    int sem_id = -1;
    int msg_id = -1;
    Sala* sala = nullptr;
};

bool stworz_ipc(IpcHandles& ipc, int parter, int balkony, int pojemnosc_szatni, int timeout_ti);
bool podlacz_ipc(IpcHandles& ipc);
void odlacz_ipc(IpcHandles& ipc);
void usun_ipc(IpcHandles& ipc);

bool sem_opusc(int sem_id, int sem_num, bool nieblokujacy = false);
void sem_podnies(int sem_id, int sem_num);
