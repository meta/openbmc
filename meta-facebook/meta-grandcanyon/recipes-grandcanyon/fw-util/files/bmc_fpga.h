#ifndef _BMC_FPGA_H_
#define _BMC_FPGA_H_
#include <string>
#include "fw-util.h"
#include <openbmc/cpld.h>

using namespace std;

// on-chip Flash IP
#define ON_CHIP_FLASH_IP_CSR_BASE        (0x00200020)
#define ON_CHIP_FLASH_USER_VER           (0x00200028)
#define ON_CHIP_FLASH_IP_DATA_REG        (0x00000000)

// Dual-boot IP
#define DUAL_BOOT_IP_BASE                (0x00200000)

// Grand Canyon 2.0 Altera FPGA Size is not same
// Support Different Altera FPGA Size attr setting
#define MAX10M25_RPD_SIZE                (0x5C000)
#define MAX10M25_CFM1_START_ADDR         (0x00064000)
#define MAX10M25_CFM1_END_ADDR           (0x000BFFFF)

#define MAX10M04_RPD_SIZE                (0x23000)
#define MAX10M04_CFM1_START_ADDR         (0x00027000)
#define MAX10M04_CFM1_END_ADDR           (0x00049FFF)

#ifdef CONFIG_GRANDCANYON2
// [GC2.0] Server FPGA second source MAX10M08: Image 1 (CFM0) is sector 5
#define MAX10M08_RPD_SIZE                (0x23000)
#define MAX10M08_CFM1_START_ADDR         (0x0002B000)
#define MAX10M08_CFM1_END_ADDR           (0x0004DFFF)

// [GC2.0] Server FPGA version string (e.g. 00060305): the 5th digit is the device
#define SERVER_FPGA_VER_DEV_IDX          (4)
#define SERVER_FPGA_VER_M04_CHAR         '0'
#define SERVER_FPGA_VER_M08_CHAR         '1'

// [GC2.0] A release zip is unpacked here; fw-util picks the .rpd for the device
#ifndef SERVER_FPGA_ZIP_DIR_TMPL
#define SERVER_FPGA_ZIP_DIR_TMPL         "/tmp/server_fpga_XXXXXX"
#endif
#endif

#define BS_FPGA_ID                       (0x01)
#define UIC_FPGA_ID                      (0x02)

#define IDENTIFY_OFFSET                  (0x20)

enum {
  CFM_IMAGE_NONE = 0,
  CFM_IMAGE_1,
  CFM_IMAGE_2,
  CFM_IMAGE_1_M04,
};

// indicate the FPGA fw location
enum {
  UIC_FPGA_LOCATION = 0,
  BIC_FPGA_LOCATION = 1,
};

class BmcFpgaComponent : public Component {
  private:
    uint8_t pld_type;
    uint8_t bus;
    uint8_t addr;
    uint8_t location;
    altera_max10_attr_t attr;
    uint32_t rpd_image_size;
    bool is_valid_image(string image, bool force);
    int create_update_image(const string& image, string update_image);
    int update_fpga(string image, string update_image);
    int update_wrapper(const string& image, bool force);
    int get_ver_str(string& s);
#ifdef CONFIG_GRANDCANYON2
    int select_server_fpga_type();
    bool is_zip_file(const string& image);
    int extract_zip(const string& zip, string& dir);
    int select_zip_image(const string& dir, uint8_t expected_comp_id, string& image);
    void remove_zip_dir(const string& dir);
    void set_attr(uint8_t type)
      {
        pld_type = type;
        if(pld_type == MAX10_10M08) //[GC2.0]fpga chip type: MAX10M08 (second source)
        {
          attr = { bus, addr, CFM_IMAGE_1,
                  MAX10M08_CFM1_START_ADDR,
                  MAX10M08_CFM1_END_ADDR,
                  ON_CHIP_FLASH_IP_CSR_BASE,
                  ON_CHIP_FLASH_IP_DATA_REG,
                  DUAL_BOOT_IP_BASE,
                  I2C_LITTLE_ENDIAN };
          rpd_image_size = MAX10M08_RPD_SIZE;
        }
        else if(pld_type == MAX10_10M04) //[GC2.0]fpga chip type: MAX10M04
        {
          attr = { bus, addr, CFM_IMAGE_1_M04,
                  MAX10M04_CFM1_START_ADDR,
                  MAX10M04_CFM1_END_ADDR,
                  ON_CHIP_FLASH_IP_CSR_BASE,
                  ON_CHIP_FLASH_IP_DATA_REG,
                  DUAL_BOOT_IP_BASE,
                  I2C_LITTLE_ENDIAN };
          rpd_image_size = MAX10M04_RPD_SIZE;
        }
        else //[GC1.0]fpga Default chip type: MAX10M25
        {
          attr = { bus, addr, CFM_IMAGE_1,
                  MAX10M25_CFM1_START_ADDR,
                  MAX10M25_CFM1_END_ADDR,
                  ON_CHIP_FLASH_IP_CSR_BASE,
                  ON_CHIP_FLASH_IP_DATA_REG,
                  DUAL_BOOT_IP_BASE,
                  I2C_LITTLE_ENDIAN };
          rpd_image_size = MAX10M25_RPD_SIZE;
        }
      }
#endif
  public:
    BmcFpgaComponent(const string& fru, const string& comp, uint8_t type, uint8_t _bus, uint8_t _addr, uint8_t _location)
      : Component(fru, comp), pld_type(type), bus(_bus), addr(_addr), location(_location), attr{}, rpd_image_size(0)
      {
#ifdef CONFIG_GRANDCANYON2
        set_attr(type);
#else
        if(pld_type == MAX10_10M04) //[GC2.0]fpga chip type: MAX10M04
        {
          attr = { bus, addr, CFM_IMAGE_1_M04, 
                  MAX10M04_CFM1_START_ADDR,
                  MAX10M04_CFM1_END_ADDR,
                  ON_CHIP_FLASH_IP_CSR_BASE,
                  ON_CHIP_FLASH_IP_DATA_REG,
                  DUAL_BOOT_IP_BASE,
                  I2C_LITTLE_ENDIAN };
          rpd_image_size = MAX10M04_RPD_SIZE;
        }
        else //[GC1.0]fpga Default chip type: MAX10M25
        {
          attr = { bus, addr, CFM_IMAGE_1, 
                  MAX10M25_CFM1_START_ADDR,
                  MAX10M25_CFM1_END_ADDR,
                  ON_CHIP_FLASH_IP_CSR_BASE,
                  ON_CHIP_FLASH_IP_DATA_REG,
                  DUAL_BOOT_IP_BASE,
                  I2C_LITTLE_ENDIAN };
          rpd_image_size = MAX10M25_RPD_SIZE;
        }
#endif
      }
    int print_version();
    int update(const string& image);
    int fupdate(const string& image);
    int get_version(json& j) override;
};

#endif
