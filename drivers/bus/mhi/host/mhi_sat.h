/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MHI_SAT_H
#define MHI_SAT_H

/* MHI core reports fatal errors to the controller, not the clients. */
#if IS_REACHABLE(CONFIG_MHI_BUS_SAT)
void mhi_sat_fatal(struct mhi_controller *cntrl);
#else
static inline void mhi_sat_fatal(struct mhi_controller *cntrl) {}
#endif
#endif
