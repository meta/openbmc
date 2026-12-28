#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include <algorithm>
#include <sys/mman.h>
#include <syslog.h>
#include <openbmc/obmc-i2c.h>
#include <facebook/bic.h>
#include <openbmc/pal.h>
#include <facebook/fbgc_common.h>
#ifdef CONFIG_GRANDCANYON2
#include <ftw.h>
#include <sys/stat.h>
#include <sys/wait.h>
#endif
#include "bmc_fpga.h"

using namespace std;

bool BmcFpgaComponent::is_valid_image(string image, bool force) {
#define REVISION_ID(x) ((x >> 4) & 0x0f)
#define COMPONENT_ID(x) (x & 0x0f)

  char read_buffer[1] = {0};
  uint8_t identity = 0;
  int size = 0, comp = 0;
  bool ret = false;
  bool board_rev_is_invalid = false;
  ifstream fpgaFile;
  uint8_t fpga_id_table[2] = {UIC_FPGA_ID, BS_FPGA_ID};
  uint8_t fw_rev_id = 0xff, board_rev_id = 0xff, expected_board_id = 0xff;
  bool is_gc2 = fbgc_common_is_grandcanyon2();

  fpgaFile.open(image, ios::in | ios::binary | ios::ate);

  if (fpgaFile.is_open() == false) {
    cout << "Failed to open image: " << image << endl;
    return false;
  }

  if (force == true) { // skip image checking
    ret = true;
    goto end;
  }
  if (is_gc2 == false) {
    size = fpgaFile.tellg();
    if (size != (MAX10M25_RPD_SIZE + IDENTIFY_OFFSET + 1)) {
      cout << "Invalid image size: " << size << endl;
      cout << "If you are updating with old version firmware, please use force update."  <<endl;
      goto end;
    }

    // Compare MD5 of image
    if (check_image_md5(image.c_str(), MAX10M25_RPD_SIZE , (MAX10M25_RPD_SIZE  + MD5_OFFSET)) < 0) {
      cout << "Image file is corrupted"<< endl;
      goto end;
    }

    // Compare signature of image
    if (check_image_signature(image.c_str(), (MAX10M25_RPD_SIZE  + SUR_SIG_OFFSET)) < 0) {
      cout << "The image is not for Grand Canyon"<< endl;
      goto end;
    }

    // Check ID of image
    fpgaFile.seekg((MAX10M25_RPD_SIZE + IDENTIFY_OFFSET), ios::beg);
    fpgaFile.read(read_buffer, sizeof(read_buffer));

    if (fpgaFile.gcount() != sizeof(read_buffer)) {
      cout << "Failed to read image file" << image << endl;
      goto end;
    }

    identity = COMPONENT_ID(read_buffer[0]);
    if (identity != fpga_id_table[location]) {
      cout << "Invalid id:" << (int)identity << endl;
      goto end;
    }

    // Check f/w and board stage
    fw_rev_id = REVISION_ID(read_buffer[0]);
  }

  switch (location) {
    case UIC_FPGA_LOCATION:
      comp = FW_BMC_FPGA;
      expected_board_id = BOARD_ID_UIC;
      if (fbgc_common_get_system_stage(&board_rev_id) < 0) {
        cout << "Failed to get stage of UIC" << endl;
        goto end;
      }
#ifdef CONFIG_GRANDCANYON2
      // Align UIC board ID to system stage
      if ((board_rev_id == UIC_STAGE_DVT) || (board_rev_id == UIC_STAGE_DVT3)) {
        board_rev_id = STAGE_DVT;
      } else if ((board_rev_id == UIC_STAGE_PVT_MAX15090) || (board_rev_id == UIC_STAGE_PVT_TPS25974_RS31332_INA233)) {
        board_rev_id = STAGE_PVT;
      } else if ((board_rev_id == UIC_STAGE_MP_MAX15090) ||  (board_rev_id == UIC_STAGE_MP_TPS25974_RS31332_INA233)) {
        board_rev_id = STAGE_MP;
      }
#else
      // Align UIC board ID to system stage
      if ((board_rev_id == UIC_STAGE_DVT) || (board_rev_id == UIC_STAGE_DVT3)) {
        board_rev_id = STAGE_DVT;
      } else if ((board_rev_id == UIC_STAGE_PVT) || (board_rev_id == UIC_STAGE_PVT3)) {
        board_rev_id = STAGE_PVT;
      } else if (board_rev_id == UIC_STAGE_MP) {
        board_rev_id = STAGE_MP;
      }
#endif
      break;
    case BIC_FPGA_LOCATION:
      comp = FW_BIC_FPGA;
      expected_board_id = BOARD_ID_SB;
      if (get_server_board_revision_id(&board_rev_id, sizeof(board_rev_id)) < 0) {
        cout << "Failed to get stage of " << (is_gc2 ? "Emerald Springs" : "Barton Springs") << endl;
        goto end;
      }
      if (board_rev_id > 0 && is_gc2 == false) {
        board_rev_id--;
      }
      break;
    default:
      goto end;
  }

  if(is_gc2){
#ifdef CONFIG_GRANDCANYON2
    if (location == BIC_FPGA_LOCATION) {
      // SUR comp_id must match the MAX10 device on board (10M04: 1, 10M08: 4)
      uint8_t expected_comp_id = (pld_type == MAX10_10M08) ? COMP_CPLD_M08 : COMP_CPLD;
      if (fbgc_common_validate_fpga_img(image.c_str(), comp, expected_comp_id, expected_board_id, board_rev_id) < 0) {
        return false;
      }
      return true;
    }
#endif
    if (fbgc_common_validate_img(image.c_str(), comp, expected_board_id, board_rev_id) < 0) {
      return false;
    }
    return true;
  }

  if ((fw_rev_id > STAGE_MP) || (board_rev_id > STAGE_MP)) {
    cout << "Wrong revision ID, f/w REV ID: " << (int)fw_rev_id << ", board REV ID: " << (int)board_rev_id << endl;
    goto end;
  }

  // PVT & MP firmware could be used in common
  if (board_rev_id < STAGE_PVT) {
    if (fw_rev_id != board_rev_id) {
      board_rev_is_invalid = true;
    }
  } else {
    if (fw_rev_id < STAGE_PVT) {
      board_rev_is_invalid = true;
    }
  }

  if (board_rev_is_invalid == true) {
    cout << "If you want to update the " << board_stage[fw_rev_id] << " f/w on the " << board_stage[board_rev_id] << " system, please use force update." << endl;
    goto end;
  }

  ret = true;

end:
  fpgaFile.close();

  return ret;
}

int BmcFpgaComponent::get_ver_str(string& s) {
  int ret = 0;
  char ver[MAX_VALUE_LEN] = {0};

  ret = pal_get_fpga_ver_cache(bus, addr, ver);
  s = string(ver);

  return ret;
}

int BmcFpgaComponent::print_version()
{
  string ver("");
  string fru_name(fru());

  transform(fru_name.begin(), fru_name.end(), fru_name.begin(), ::toupper);

  if (get_ver_str(ver) < 0) {
    cout << "Error in getting the version of " + fru_name << endl;
  } else {
    cout << fru_name << " FPGA Version: 0x" << ver << endl;
  }

  return 0;
}

int BmcFpgaComponent::get_version(json& j) {
  string ver("");

  if (get_ver_str(ver) < 0) {
    cout << "Error in getting the version of " + fru() << endl;
    j["VERSION"] = "error_returned";
  } else {
    j["VERSION"] = ver;
  }
  return FW_STATUS_SUCCESS;
}

int BmcFpgaComponent::create_update_image(const string& image, string update_image)
{
  int ret = 0;
  vector<char> buffer(rpd_image_size);

  ifstream inFpgaFile(image, ifstream::binary);
  ofstream outFpgaFile(update_image, ofstream::binary);

  if (inFpgaFile.is_open() == false || outFpgaFile.is_open() == false) {
    goto end;
  }

  inFpgaFile.read(buffer.data(), rpd_image_size);

  if (inFpgaFile.bad() == true) {
    cout << "Failed to read image: " << image << endl;
    ret = -1;
    goto end;
  }

  outFpgaFile.write(buffer.data(), rpd_image_size);

  if (outFpgaFile.bad() == true) {
    cout << "Failed to write update image: " << update_image << endl;
    ret = -1;
    goto end;
  }

end:
  if (inFpgaFile.is_open() == true) {
    inFpgaFile.close();
  } else {
    cout << "Failed to open image: " << image << endl;
    ret = -1;
  }
  if (outFpgaFile.is_open() == true) {
    outFpgaFile.close();
  } else {
    cout << "Failed to open update image: " << update_image << endl;
    ret = -1;
  }

  return ret;
}

int BmcFpgaComponent::update_fpga(string image, string update_image)
{
  int ret = 0;
  char key[32] = {0};
  string fru_name(fru());

  transform(fru_name.begin(), fru_name.end(), fru_name.begin(), ::toupper);

  syslog(LOG_CRIT, "Updating %s FPGA. File: %s", fru_name.c_str(), image.c_str());
  if (cpld_intf_open(pld_type, INTF_I2C, &attr) != 0) {
    cout << "Cannot open i2c!" << endl;
    ret = FW_STATUS_FAILURE;
  } else {
    ret = cpld_program((char *)update_image.c_str(), key, false);
    cpld_intf_close();
    if ( ret < 0 ) {
      cout << "Error Occur at updating FPGA FW!" << endl;
    }
  }

  syslog(LOG_CRIT, "Updated %s FPGA. File: %s. Result: %s", fru_name.c_str(), image.c_str(), (ret < 0) ? "Fail" : "Success");
  remove(update_image.c_str());

  return ret;
}

#ifdef CONFIG_GRANDCANYON2
// Server FPGA has two sources (MAX10M04 / MAX10M08) with the same RPD size but
// different CFM layout. The running FPGA version encodes the device in its
// 5th digit (0: 10M04, 1: 10M08). Read it over I2C now instead of trusting the
// version cached at 12V on, and refuse to update if it can't be read.
int BmcFpgaComponent::select_server_fpga_type()
{
  string ver("");
  uint8_t type = MAX10_10M04;

  if (pal_set_fpga_ver_cache(bus, addr) != 0) {
    cout << "Failed to read server FPGA version, cannot identify the server FPGA device" << endl;
    syslog(LOG_WARNING, "%s(): failed to read server FPGA version on bus %u addr 0x%02X", __func__, bus, addr);
    return -1;
  }

  if ((get_ver_str(ver) < 0) || (ver.length() <= SERVER_FPGA_VER_DEV_IDX)) {
    cout << "Failed to read server FPGA version, cannot identify the server FPGA device" << endl;
    syslog(LOG_WARNING, "%s(): invalid server FPGA version: %s", __func__, ver.c_str());
    return -1;
  }

  if (ver[SERVER_FPGA_VER_DEV_IDX] == SERVER_FPGA_VER_M08_CHAR) {
    type = MAX10_10M08;
  } else if (ver[SERVER_FPGA_VER_DEV_IDX] == SERVER_FPGA_VER_M04_CHAR) {
    type = MAX10_10M04;
  } else {
    cout << "Unknown server FPGA device in FPGA version: 0x" << ver << endl;
    syslog(LOG_WARNING, "%s(): unknown server FPGA device in FPGA version: %s", __func__, ver.c_str());
    return -1;
  }

  set_attr(type);
  cout << "Server FPGA device: " << ((type == MAX10_10M08) ? "MAX10-10M08" : "MAX10-10M04")
       << " (FPGA version: 0x" << ver << ")" << endl;
  return 0;
}
#endif

#ifdef CONFIG_GRANDCANYON2
// A release zip holds the signed .rpd for both MAX10 devices.
bool BmcFpgaComponent::is_zip_file(const string& image)
{
  uint8_t magic[4] = {0};
  ifstream f(image, ifstream::binary);

  if (f.is_open() == false) {
    return false;
  }
  f.read((char *)magic, sizeof(magic));
  if (f.gcount() != sizeof(magic)) {
    return false;
  }
  // "PK\x03\x04": local file header, "PK\x05\x06": empty archive
  return (magic[0] == 'P') && (magic[1] == 'K') &&
         (((magic[2] == 0x03) && (magic[3] == 0x04)) || ((magic[2] == 0x05) && (magic[3] == 0x06)));
}

static int remove_entry(const char *path, const struct stat *, int, struct FTW *)
{
  return remove(path);
}

void BmcFpgaComponent::remove_zip_dir(const string& dir)
{
  if (dir.empty() == false) {
    nftw(dir.c_str(), remove_entry, 16, FTW_DEPTH | FTW_PHYS);
  }
}

// Unzip into a new directory under /tmp. busybox unzip strips "../" and
// absolute paths, so entries can't land outside the directory.
int BmcFpgaComponent::extract_zip(const string& zip, string& dir)
{
  char tmpl[] = SERVER_FPGA_ZIP_DIR_TMPL;
  int status = 0;
  pid_t pid;

  if (mkdtemp(tmpl) == NULL) {
    cout << "Failed to create a directory for the zip file" << endl;
    return -1;
  }
  dir = tmpl;

  pid = fork();
  if (pid < 0) {
    cout << "Failed to unzip " << zip << endl;
    return -1;
  }
  if (pid == 0) {
    execlp("unzip", "unzip", "-o", "-q", zip.c_str(), "-d", tmpl, (char *)NULL);
    _exit(127);
  }
  if ((waitpid(pid, &status, 0) != pid) || !WIFEXITED(status) || (WEXITSTATUS(status) != 0)) {
    cout << "Failed to unzip " << zip << ": not a valid zip file" << endl;
    return -1;
  }
  return 0;
}

static vector<string> g_zip_rpd_files;

static int collect_rpd(const char *path, const struct stat *st, int type, struct FTW *)
{
  string name(path);

  if ((type == FTW_F) && S_ISREG(st->st_mode) && (name.length() > 4)) {
    string ext = name.substr(name.length() - 4);
    transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    if (ext == ".rpd") {
      g_zip_rpd_files.push_back(name);
    }
  }
  return 0;
}

// Pick the one .rpd whose SUR comp_id matches the device on board.
int BmcFpgaComponent::select_zip_image(const string& dir, uint8_t expected_comp_id, string& image)
{
  sur_error_proof_info_t sur;
  struct stat st;
  vector<string> matched;
  const char *want = (expected_comp_id == COMP_CPLD_M08) ? "MAX10-10M08" : "MAX10-10M04";

  g_zip_rpd_files.clear();
  if (nftw(dir.c_str(), collect_rpd, 16, FTW_PHYS) != 0) {
    cout << "Failed to read the unzipped files" << endl;
    return -1;
  }
  sort(g_zip_rpd_files.begin(), g_zip_rpd_files.end());

  for (const auto& f : g_zip_rpd_files) {
    string name = f.substr(dir.length() + 1);
    // Only a signed server FPGA image is a candidate
    if ((stat(f.c_str(), &st) != 0) || (st.st_size != (off_t)(rpd_image_size + SUR_TOTAL_SIZE)) ||
        (fbgc_common_get_img_sur_info(f.c_str(), FW_BIC_FPGA, &sur) < 0)) {
      cout << "Skip " << name << ": not a signed server FPGA image" << endl;
      continue;
    }
    cout << "Found " << name << " (comp_id " << (int)sur.comp_id << ")" << endl;
    if (sur.comp_id == expected_comp_id) {
      matched.push_back(f);
    }
  }

  if (matched.size() != 1) {
    cout << (matched.empty() ? "No" : "More than one") << " image for " << want
         << " in the zip file. Update blocked." << endl;
    syslog(LOG_WARNING, "%s(): %zu images for %s in the zip file", __func__, matched.size(), want);
    return -1;
  }

  image = matched[0];
  cout << "Selected " << image.substr(dir.length() + 1) << " for " << want << endl;
  return 0;
}
#endif

int BmcFpgaComponent::update_wrapper(const string& image, bool force)
{
#ifdef CONFIG_GRANDCANYON2
  string fw_image(image);
  string zip_dir("");
  int ret = FW_STATUS_FAILURE;

  if (location == BIC_FPGA_LOCATION) {
    if (select_server_fpga_type() < 0) {
      return FW_STATUS_FAILURE;
    }

    if (is_zip_file(image)) {
      uint8_t expected_comp_id = (pld_type == MAX10_10M08) ? COMP_CPLD_M08 : COMP_CPLD;
      if ((extract_zip(image, zip_dir) < 0) ||
          (select_zip_image(zip_dir, expected_comp_id, fw_image) < 0)) {
        remove_zip_dir(zip_dir);
        return FW_STATUS_FAILURE;
      }
    }
  }

  string update_image(fw_image + "-tmp");

  if ((is_valid_image(fw_image, force) == true) &&
      (create_update_image(fw_image, update_image) == 0)) {
    ret = update_fpga(fw_image, update_image);
  }

  remove_zip_dir(zip_dir);
  return ret;
#else
  string update_image(image + "-tmp");

  if (is_valid_image(image, force) == false) {
    return FW_STATUS_FAILURE;
  }

  if (create_update_image(image, update_image) < 0) {
    return FW_STATUS_FAILURE;
  }

  return update_fpga(image, update_image);
#endif
}

int BmcFpgaComponent::update(const string& image)
{
  return update_wrapper(image, false);
}

int BmcFpgaComponent::fupdate(const string& image)
{
  return update_wrapper(image, true);
}
