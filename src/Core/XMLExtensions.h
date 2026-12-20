/*

OOXMLExtensions.h

Extensions to Foundation property list classes to export property lists in
XML format, which both Cocoa and GNUstep can read. This is done because
GNUstep defaults to writing a version of OpenStep text-based property lists
that Cocoa can't understand. The XML format is understood by both
implementations, although GNUstep complains about not being able to find the
DTD.

Oolite
Copyright (C) 2004-2013 Giles C Williams and contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
MA 02110-1301, USA.

*/

#pragma once

#include <expected>
#include <string>

#include "Foundation.h"
#include "oofnd/PList.hpp"

/*	OOWriteXMLPListToFile()
        Write a property list to a file as an XML property list, atomically (the
   retired dictionary category method
   -writeOOXMLToFile:atomically:errorDescription:, which always wrote
   atomically). On failure the error is a description: "could not convert
   property list to XML: <reason>" or "could not write data to <path>."
*/
namespace oo {

std::expected<void, std::string> WriteXMLPListToFile(const oo::PList& plist,
                                                     const std::string& path);

// Writes a property list to a file as JSON (oo::writeJSONPList), atomically.
// oo::PropertyListFromFile reads the file back as the same property list. On
// failure the error is "could not convert property list to JSON: <reason>" or
// "could not write data to <path>."
std::expected<void, std::string> WriteJSONPListToFile(const oo::PList& plist,
                                                      const std::string& path);

}  // namespace oo
