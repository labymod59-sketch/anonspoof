#include <windows.h>
#include <winioctl.h>
#include <iostream>
#include <string>
#include <vector>
#include <random>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <map>
#include <cstdlib>
#include <ctime>

#pragma comment(lib, "advapi32.lib")

// Фикс для Volume Serial (отсутствует в стандартном winioctl.h)
#ifndef FSCTL_GET_VOLUME_SERIAL_NUMBER
#define FSCTL_GET_VOLUME_SERIAL_NUMBER CTL_CODE(IOCTL_VOLUME_BASE, 0x0005, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef FSCTL_SET_VOLUME_SERIAL_NUMBER
#define FSCTL_SET_VOLUME_SERIAL_NUMBER CTL_CODE(IOCTL_VOLUME_BASE, 0x0007, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#endif

// --- УТИЛИТЫ ---
std::string GenerateRandomHex(size_t length) {
    const char hex_chars[] = "0123456789ABCDEF";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 15);
    std::string hex;
    for (size_t i = 0; i < length; ++i) hex += hex_chars[dis(gen)];
    return hex;
}

std::string ReadRegString(HKEY hKeyRoot, const std::string& subKey, const std::string& valueName) {
    HKEY hKey;
    char buffer[512];
    DWORD bufferSize = sizeof(buffer);
    if (RegOpenKeyExA(hKeyRoot, subKey.c_str(), 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        if (RegQueryValueExA(hKey, valueName.c_str(), NULL, NULL, (LPBYTE)buffer, &bufferSize) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return std::string(buffer);
        }
        RegCloseKey(hKey);
    }
    return "";
}

bool WriteRegString(HKEY hKeyRoot, const std::string& subKey, const std::string& valueName, const std::string& value) {
    HKEY hKey;
    if (RegOpenKeyExA(hKeyRoot, subKey.c_str(), 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        bool result = (RegSetValueExA(hKey, valueName.c_str(), 0, REG_SZ, (const BYTE*)value.c_str(), value.length() + 1) == ERROR_SUCCESS);
        RegCloseKey(hKey);
        return result;
    }
    return false;
}

// --- БЭКАП И ВОССТАНОВЛЕНИЕ ---
const std::string BACKUP_FILE = "hwid_backup.ini";
std::map<std::string, std::string> backups;

void BackupValue(const std::string& key, const std::string& value) {
    backups[key] = value;
}

void SaveBackup() {
    std::ofstream out(BACKUP_FILE);
    for (const auto& pair : backups) {
        out << pair.first << "=" << pair.second << "\n";
    }
    out.close();
}

void LoadBackup() {
    std::ifstream in(BACKUP_FILE);
    std::string line;
    while (std::getline(in, line)) {
        size_t pos = line.find('=');
        if (pos != std::string::npos) {
            backups[line.substr(0, pos)] = line.substr(pos + 1);
        }
    }
    in.close();
}

// --- СПУФЕРЫ ---
void SpoofMachineGUID() {
    std::string path = "SOFTWARE\\Microsoft\\Cryptography";
    std::string current = ReadRegString(HKEY_LOCAL_MACHINE, path, "MachineGuid");
    if (current.empty()) return;
    
    BackupValue("MachineGuid", current);
    std::string newGuid = GenerateRandomHex(8) + "-" + GenerateRandomHex(4) + "-" + GenerateRandomHex(4) + "-" + GenerateRandomHex(4) + "-" + GenerateRandomHex(12);
    WriteRegString(HKEY_LOCAL_MACHINE, path, "MachineGuid", newGuid);
    std::cout << "[+] Machine GUID: Spoofed\n";
}

void SpoofProductID() {
    std::string path = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string current = ReadRegString(HKEY_LOCAL_MACHINE, path, "ProductId");
    if (current.empty()) return;
    
    BackupValue("ProductId", current);
    std::string newId = "00" + std::to_string(rand() % 90000 + 10000) + "-" + std::to_string(rand() % 90000 + 10000) + "-" + std::to_string(rand() % 90000 + 10000) + "-" + std::to_string(rand() % 90000 + 10000);
    WriteRegString(HKEY_LOCAL_MACHINE, path, "ProductId", newId);
    std::cout << "[+] Product ID: Spoofed\n";
}

void SpoofVolumeSerial() {
    HANDLE hDevice = CreateFileW(L"\\\\.\\C:", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hDevice == INVALID_HANDLE_VALUE) {
        std::cout << "[-] Volume Serial: Failed (Run as Admin?)\n";
        return;
    }

    DWORD bytesReturned;
    DWORD currentSerial = 0;
    DeviceIoControl(hDevice, FSCTL_GET_VOLUME_SERIAL_NUMBER, NULL, 0, &currentSerial, sizeof(currentSerial), &bytesReturned, NULL);
    
    BackupValue("VolumeSerial", std::to_string(currentSerial));

    DWORD newSerial = std::stoul(GenerateRandomHex(8), nullptr, 16);
    DeviceIoControl(hDevice, FSCTL_SET_VOLUME_SERIAL_NUMBER, &newSerial, sizeof(newSerial), NULL, 0, &bytesReturned, NULL);
    
    CloseHandle(hDevice);
    std::cout << "[+] Volume Serial: Spoofed\n";
}

void SpoofComputerName() {
    char currentName[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = sizeof(currentName);
    if (GetComputerNameA(currentName, &size)) {
        BackupValue("ComputerName", std::string(currentName));
    }
    
    std::string newName = "DESKTOP-" + GenerateRandomHex(7);
    if (SetComputerNameA(newName.c_str())) {
        std::cout << "[+] Computer Name: Spoofed (Reboot required)\n";
    }
}

void CleanTraces() {
    std::cout << "[*] Cleaning Event Logs, Prefetch, Temp...\n";
    system("wevtutil cl System > nul 2>&1");
    system("wevtutil cl Application > nul 2>&1");
    system("wevtutil cl Security > nul 2>&1");
    system("del /f /s /q C:\\Windows\\Prefetch\\* > nul 2>&1");
    system("del /f /s /q %TEMP%\\* > nul 2>&1");
    std::cout << "[+] Traces Cleaned\n";
}

// --- ВОССТАНОВЛЕНИЕ ---
void RestoreAll() {
    LoadBackup();
    if (backups.empty()) {
        std::cout << "[-] No backup file found!\n";
        return;
    }

    std::cout << "[*] Restoring original HWID...\n";
    
    if (backups.count("MachineGuid")) WriteRegString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid", backups["MachineGuid"]);
    if (backups.count("ProductId")) WriteRegString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "ProductId", backups["ProductId"]);
    if (backups.count("ComputerName")) SetComputerNameA(backups["ComputerName"].c_str());
    
    if (backups.count("VolumeSerial")) {
        HANDLE hDevice = CreateFileW(L"\\\\.\\C:", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hDevice != INVALID_HANDLE_VALUE) {
            DWORD bytesReturned;
            DWORD oldSerial = std::stoul(backups["VolumeSerial"]);
            DeviceIoControl(hDevice, FSCTL_SET_VOLUME_SERIAL_NUMBER, &oldSerial, sizeof(oldSerial), NULL, 0, &bytesReturned, NULL);
            CloseHandle(hDevice);
        }
    }
    std::cout << "[+] Restore Complete! Please reboot.\n";
}

int main() {
    SetConsoleTitleA("Anon HWID Spoofer (Backup/Restore)");
    srand((unsigned)time(NULL));
    
    std::cout << "======================================\n";
    std::cout << "   Anon HWID Spoofer (with Backup)\n";
    std::cout << "======================================\n";
    std::cout << "[1] Spoof All (and backup original)\n";
    std::cout << "[2] Restore Original HWID\n";
    std::cout << "[3] Clean Traces (Logs/Prefetch)\n";
    std::cout << "[0] Exit\n";
    std::cout << "Choose: ";

    int choice;
    std::cin >> choice;

    if (choice == 1) {
        SpoofMachineGUID();
        SpoofProductID();
        SpoofVolumeSerial();
        SpoofComputerName();
        CleanTraces();
        SaveBackup();
        std::cout << "\n[+] DONE. Reboot required for full effect.\n";
    }
    else if (choice == 2) {
        RestoreAll();
    }
    else if (choice == 3) {
        CleanTraces();
    }

    std::cout << "\nPress Enter to exit...\n";
    std::cin.ignore();
    std::cin.get();
    return 0;
}
