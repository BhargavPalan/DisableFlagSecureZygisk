/*
 * Copyright (C) 2017 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "slicer/common.h"

#include <stdio.h>
#include <stdlib.h>
#include <cstdarg>
#include <set>
#include <utility>

namespace slicer {

// Helper for the default SLICER_CHECK() policy
void _checkFailed(const char* expr, int line, const char* file) {
  printf("\nSLICER_CHECK failed [%s] at %s:%d\n\n", expr, file, line);
  abort();
}

// Helper for the default SLICER_WEAK_CHECK() policy
//
// NOTE: the original de-duplicated with a thread_local std::set; TLS relocations are
// not supported by ReZygisk's custom module loader, so duplicates are simply printed.
//
void _weakCheckFailed(const char* expr, int line, const char* file) {
  printf("\nSLICER_WEAK_CHECK failed [%s] at %s:%d\n\n", expr, file, line);
}

// Prints a formatted message and aborts
void _fatal(const char* format, ...) {
  va_list args;
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  abort();
}

} // namespace slicer
