#ifndef SERVICEROUTINES_POSTENTITIESTEMPORAL_H_
#define SERVICEROUTINES_POSTENTITIESTEMPORAL_H_

//
// FILE            postEntitiesTemporal.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /ngsi-ld/v1/temporal/entities — § 11.2.2 / TS 104-176 § 8.2.3.2.
// Create or Update Temporal Evolution of an Entity.
//

#include <stdbool.h>

extern bool postEntitiesTemporal(void);

#endif  // SERVICEROUTINES_POSTENTITIESTEMPORAL_H_
