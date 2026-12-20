#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <libusb.h>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>
#include <string_view>

#define VID_SONY            0x054c
#define PID_PSVR2           0x0cde
#define IFACE_NUM           0xa
#define IFACE_UPLOAD       0x04
#define EP_UPLOAD           0x04
#define CHUNK_SIZE          1024

#pragma pack(push, 1)
struct FirmwareInfo {
    uint32_t Version;
    uint32_t Reserved0;
    char CommitHash[40];
    uint32_t Unknown0;
    uint32_t Unknown1;
    char PcbId[16];
    uint32_t Unknown2;
    uint32_t Reserved1;
    uint32_t RecoveryVersion;
};

struct CupHeader {
    char magic[4];
    uint32_t version;
};
#pragma pack(pop)

std::ifstream fw_file;
libusb_context *ctx = NULL;
libusb_device_handle *handle = NULL;

// Assumes Sony's PS4/PS5 convention: BCD major.minor in the upper 16 bits, internal build in the lower 16 bits (e.g. 0x07400001 -> 7.40)
std::string format_version(uint32_t version) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "%X.%02X", (version >> 24) & 0xFF, (version >> 16) & 0xFF);
    return buf;
}

void cleanup() {
    if (fw_file.is_open()) fw_file.close();
    if (handle) {
        libusb_release_interface(handle, IFACE_NUM);
        libusb_attach_kernel_driver(handle, IFACE_NUM);
        libusb_close(handle);
    }
    libusb_exit(ctx);
}

int main(int argc, char *argv[]) {
    const char *filepath = NULL;
    
    CupHeader cup_hdr;
    uint32_t file_size = 0;

    if (argc == 2) {
        filepath = argv[1];
        fw_file.open(filepath, std::ios::binary);
        if (!fw_file) {
            std::cerr << "Failed to open firmware file: " << filepath << std::endl;
            return 1;
        }

        // Determine exact file size
        fw_file.seekg(0, std::ios::end);
        file_size = fw_file.tellg();
        fw_file.seekg(0, std::ios::beg);

        // Get firmware version and store for later
        fw_file.read(reinterpret_cast<char*>(&cup_hdr), sizeof(cup_hdr));

        // Back to the beginning again
        fw_file.seekg(0, std::ios::beg);
        
    } else if (argc > 2) {
        std::cerr << "Usage: " << argv[0] << " [firmware.cup]" << std::endl;
        return 1;
    }

    if (libusb_init(&ctx) < 0) {
        std::cerr << "Failed to init libusb" << std::endl;
        if (fw_file.is_open()) fw_file.close();
        return 1;
    }

    handle = libusb_open_device_with_vid_pid(ctx, VID_SONY, PID_PSVR2);
    if (!handle) {
        std::cerr << "PSVR2 not found (054c:0cde). Check permissions or USB connection." << std::endl;
        cleanup();
        return 1;
    }

    if (libusb_kernel_driver_active(handle, IFACE_NUM) == 1) {
        if (libusb_detach_kernel_driver(handle, IFACE_NUM) == 0) {
            std::cout << "Kernel driver detached successfully." << std::endl;
        }
    }

    if (libusb_claim_interface(handle, IFACE_NUM) < 0) {
        std::cerr << "Failed to claim interface " << IFACE_NUM << std::endl;
        cleanup();
        return 1;
    }
    
    const int HEADER_SIZE = 8;
    uint32_t buf_size = sizeof(FirmwareInfo);
    uint8_t info_buffer[HEADER_SIZE + sizeof(FirmwareInfo)] = {0}; 

    {
        int ctrl_res = libusb_control_transfer(
            handle,
            0xC2, 
            0x01,    
            0x81,  
            0x00,    
            info_buffer,
            sizeof(info_buffer),
            1000
        );

        if (ctrl_res < 0) {
            std::cerr << "Failed to fetch FirmwareInfo: " << libusb_error_name(ctrl_res) << std::endl;
            cleanup();
            return 1;
        }
    }

    // The actual payload starts after the 8-byte header
    FirmwareInfo* fw_info = reinterpret_cast<FirmwareInfo*>(&info_buffer[HEADER_SIZE]);

    std::string_view commit(fw_info->CommitHash, 40);
    std::string_view pcb(fw_info->PcbId, 16);

    std::cout << std::endl
                << "--- PSVR2 Firmware Information ---" << std::endl
                << "Version:          " << format_version(fw_info->Version) << std::endl
                << "Version (raw):    0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << fw_info->Version << std::dec << std::endl
                << "Recovery Version: " << format_version(fw_info->RecoveryVersion) << std::endl
                << "Recovery (raw):   0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << fw_info->RecoveryVersion << std::dec << std::endl
                << "Commit Hash:      " << commit.substr(0, commit.find('\0')) << std::endl
                << "PCB ID:           " << pcb.substr(0, pcb.find('\0')) << std::endl
                << "----------------------------------" << std::endl << std::endl;

    // If no file was provided, we're done here.
    if (!fw_file.is_open()) {
        cleanup();
        return 0;
    }

    char response;
    std::cout << "Target firmware file: " << filepath << " (" << file_size << " bytes)" << std::endl;
    std::cout << "File firmware version: " << format_version(cup_hdr.version) << std::endl;
    std::cout << "File firmware version (raw): 0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << cup_hdr.version << std::dec << std::endl;
    std::cout << "Are you absolutely sure you want to flash this firmware to the headset? (y/N): ";
    std::cin >> response;

    if (response != 'y' && response != 'Y') {
        std::cout << "Update aborted by user." << std::endl;
        cleanup();
        return 0;
    }

    uint8_t start_cmd[12];
    start_cmd[0] = 0x02;
    start_cmd[1] = 0x00;
    start_cmd[2] = 0x01;
    start_cmd[3] = 0x00;
    start_cmd[4] = 0x04;
    start_cmd[5] = 0x00;
    start_cmd[6] = 0x00;
    start_cmd[7] = 0x00;
    
    // File size
    start_cmd[8]  = file_size & 0xFF;
    start_cmd[9]  = (file_size >> 8) & 0xFF;
    start_cmd[10] = (file_size >> 16) & 0xFF;
    start_cmd[11] = (file_size >> 24) & 0xFF;

    std::cout << std::endl << "Sending start update command..." << std::endl;
    
    {
        int ctrl_res = libusb_control_transfer(
            handle,
            0x42, 
            9,    
            0x8,  
            0,    
            start_cmd,
            sizeof(start_cmd),
            1000
        );

        if (ctrl_res < 0) {
            std::cerr << "Failed to send start command: " << libusb_error_name(ctrl_res) << std::endl;
            cleanup();
            return 1;
        }
    }

    if (libusb_kernel_driver_active(handle, IFACE_UPLOAD) == 1) {
        libusb_detach_kernel_driver(handle, IFACE_UPLOAD);
    }
    if (libusb_claim_interface(handle, IFACE_UPLOAD) < 0) {
        std::cerr << "Failed to claim upload interface " << IFACE_UPLOAD << std::endl;
        cleanup();
        return 1;
    }

    std::cout << "Starting firmware upload..." << std::endl;
    
    uint8_t chunk[CHUNK_SIZE];
    int transferred;
    uint32_t total_sent = 0;

    while (true) {
        fw_file.read(reinterpret_cast<char*>(chunk), CHUNK_SIZE);
        size_t bytes_read = fw_file.gcount();
        if (bytes_read == 0) break;

        int r = libusb_bulk_transfer(
            handle, 
            EP_UPLOAD, 
            chunk, 
            bytes_read, 
            &transferred, 
            1000
        );

        if (r != 0) {
            std::cerr << std::endl << "Transfer error at " << total_sent << " bytes: " << libusb_error_name(r) << std::endl;
            break;
        }

        total_sent += transferred;
        std::cout << "\rSent: " << total_sent << " / " << file_size << " bytes (" 
                    << std::fixed << std::setprecision(1) << ((float)total_sent / file_size) * 100 << "%)" 
                    << std::flush;
    }
    std::cout << std::endl << "Upload complete." << std::endl;

    cleanup();
    return 0;
}