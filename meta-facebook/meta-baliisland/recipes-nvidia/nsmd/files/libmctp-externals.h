#ifndef _LIBMCTP_EXTERNALS_H
#define _LIBMCTP_EXTERNALS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	MCTP_TAG_PLDM = 0,
	MCTP_TAG_SPDM = 1,
	MCTP_TAG_VDM = 2,
	MCTP_TAG_NSM = 3,
	MCTP_TAG_NSM_ASYNC = 4,
	MCTP_TAG_NVME = 5,
	MCTP_TAG_NCSI = 6
} mctp_tag_t;

#define LIBMCTP_TAG_OWNER_MASK 0x08
#define LIBMCTP_TAG_MASK       0x07

#ifdef __cplusplus
}
#endif

#endif /* _LIBMCTP_EXTERNALS_H */

