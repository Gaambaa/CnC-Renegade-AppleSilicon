/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**	Copyright 2025 CnC Rebel Developers.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/* $Header: /G/wwlib/bittype.h 4     4/02/99 1:37p Eric_c $ */
/***************************************************************************
 ***                  Confidential - Westwood Studios                    ***
 ***************************************************************************
 *                                                                         *
 *                 Project Name : Voxel Technology                         *
 *                                                                         *
 *                    File Name : BITTYPE.H                                *
 *                                                                         *
 *                   Programmer : Greg Hjelstrom                           *
 *                                                                         *
 *                   Start Date : 02/24/97                                 *
 *                                                                         *
 *                  Last Update : February 24, 1997 [GH]                   *
 *                                                                         *
 *-------------------------------------------------------------------------*
 * Functions:                                                              *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */
#pragma once

#ifndef BITTYPE_H
#define BITTYPE_H

#include <cstdint>

// Fixed-size types. These used to be `long` based, which is 64 bits on LP64 platforms
// (macOS, iOS, Linux) and silently broke every on-disk and on-wire structure.
typedef std::uint8_t uint8;
typedef std::uint16_t uint16;
#ifdef _WIN32
// Unchanged on Windows (long is 32 bits there) so DWORD/uint32 stay interchangeable.
typedef unsigned long uint32;
typedef signed long sint32;
#else
typedef std::uint32_t uint32;
typedef std::int32_t sint32;
#endif
typedef unsigned int uint;

typedef std::int8_t sint8;
typedef std::int16_t sint16;
typedef signed int sint;

static_assert(sizeof(uint32) == 4 && sizeof(sint32) == 4, "uint32/sint32 must be 32 bits");

typedef float float32;
typedef double float64;

#ifdef _WIN32
// Must match <windows.h> exactly.
typedef unsigned long DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef unsigned short USHORT;
typedef const char *LPCSTR;
typedef unsigned int UINT;
typedef unsigned long ULONG;
#endif // other platforms: provided by Platform/compat/rebel_compat.h

#endif // BITTYPE_H
