#ifndef SERVICEROUTINES_DELETEENTITYTEMPORAL_H_
#define SERVICEROUTINES_DELETEENTITYTEMPORAL_H_

//
// FILE            deleteEntityTemporal.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// DELETE /ngsi-ld/v1/temporal/entities/{id} — § 11.2.7 / TS 104-176 § 8.3.3.2.
//

#include <stdbool.h>

extern bool deleteEntityTemporal(void);

#endif  // SERVICEROUTINES_DELETEENTITYTEMPORAL_H_
