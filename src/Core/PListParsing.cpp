/*

OOPListParsing.m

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

#include "PListParsing.h"

#include <string>

#include "Universe.h"
#include "oofnd/FileSystem.hpp"
#include "oofnd/Log.hpp"
#include "oofnd/PListFile.hpp"
#include "oofnd/PListParsing.hpp"

namespace oo {

oo::PList PropertyListFromData(const std::optional<oo::Data>& data,
                               const std::optional<std::string>& whereFrom) {
  oo::PList result;

  const std::string source = whereFrom.value_or("<data in memory>");
  if (UNIVERSE != nullptr) {
    OO_LOG("plist.information", "Parsing {} as a property list.", source);
  }

  if (data.has_value()) {
    // oo::parsePropertyList changes an Apple DTD line first, as
    // ChangeDTDIfApplicable did.
    const std::string_view bytes(reinterpret_cast<const char*>(data->bytes()),
                                 data->length());
    const std::expected<oo::PList, oo::PListError> parsed =
        oo::parsePropertyList(bytes);
    if (parsed) result = *parsed;
    if (result.isNull()) {
      // parser failed
      // Ensure we can say something sensible...
      const std::string error = parsed ? std::string("<no error message>")
                                       : parsed.error().description();

      OO_LOG("plist.parse.failed", "Failed to parse {} as a property list.\n{}",
             source, error);
    }
  }

  return result;
}

}  // namespace oo

namespace {

// Whether this is the first time the JSON5 file `source` has been read in place
// of a property list beside it.
bool FirstShadowingBy(const std::string& source) {
  static std::mutex mutex;
  static std::set<std::string> reported;
  const std::lock_guard<std::mutex> lock(mutex);
  return reported.insert(source).second;
}

}  // namespace

// A <name>.json5 beside <name>.plist is read instead of it, a <name>.json is
// read where there is neither, and a .json5 or .json path is read as JSON5
// (oofnd/PListFile.hpp). A file under any other name is JSON or a property
// list, told apart by what it holds.
namespace oo {

oo::PList PropertyListFromFile(const std::string& path) {
  oo::PList result;

  // Load file, if it exists...
  oo::PListFileLoad load = oo::loadPListFile(
      path, [](const std::string& p) { return oo::DataFromOXZFile(p); });
  if (load.isJSON5) {
    if (UNIVERSE != nullptr) {
      OO_LOG("plist.information", "Parsing {} as JSON5.", load.source);
    }
    // (once for each file: an AI's state machine is loaded again and again)
    if (load.shadowedPlist && FirstShadowingBy(load.source)) {
      OO_LOG("plist.json5.shadowed",
             "Both {} and {} exist; reading the first and ignoring the "
             "property list.",
             load.source, path);
    }
    if (load.error.has_value()) {
      OO_LOG("plist.parse.failed", "Failed to parse {} as JSON5.\n{}",
             load.source, load.error->description());
    }
    result = std::move(load.plist);
  } else if (load.plistData.has_value()) {
    // ...and parse it
    if (oo::json5PathFor(path).has_value()) {
      result = PropertyListFromData(load.plistData, path);
    } else {
      // Not a .plist by name (a saved game): JSON, or the property list an
      // older build wrote. Only when neither reads does the property list
      // parser report, through PropertyListFromData.
      bool readAsJSON = false;
      std::expected<oo::PList, oo::PListError> parsed =
          oo::parsePropertyListOrJSON(load.plistData->stringView(),
                                      &readAsJSON);
      if (parsed && readAsJSON) {
        if (UNIVERSE != nullptr) {
          OO_LOG("plist.information", "Parsing {} as JSON.", path);
        }
        result = std::move(*parsed);
      } else {
        result = PropertyListFromData(load.plistData, path);
      }
    }
  }
  // Non-existent file is not an error.

  return result;
}

}  // namespace oo
