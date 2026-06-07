/*
    Support for FAI GAC precision flying GPS recordings.

    Copyright (C) 2026 Lukas Behounek, l.behounek@gmail.com
    Copyright (C) 2026 Robert Lipe, robertlipe+source@gpsbabel.org

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

 */
#ifndef GAC_H_INCLUDED_
#define GAC_H_INCLUDED_

#include <QByteArray>        // for QByteArray
#include <QString>           // for QString
#include <QVector>           // for QVector

#include "defs.h"
#include "format.h"          // for Format
#include "gbfile.h"          // for gbfile
#include "option.h"          // for OptionString
#include "src/core/datetime.h"  // for DateTime


class GacFormat : public Format
{
public:
  using Format::Format;

  /* Member Functions */

  QVector<arglist_t>* get_args() override
  {
    return &gac_args;
  }

  ff_type get_type() const override
  {
    return ff_type_file;
  }

  QVector<ff_cap> get_cap() const override
  {
    return {
      ff_cap_none   /* waypoints */,
      ff_cap_write  /* tracks */,
      ff_cap_none   /* routes */
    };
  }

  void wr_init(const QString& fname) override;
  void write() override;
  void wr_deinit() override;

private:
  /* Member Functions */

  static QByteArray latlon2str(const Waypoint* wpt);
  static QByteArray date2str(const gpsbabel::DateTime& dt);
  static QByteArray tod2str(const gpsbabel::DateTime& tod);
  void wr_header(const gpsbabel::DateTime& date);
  void wr_fix_record(const Waypoint* wpt);

  /* Data Members */

  gbfile* file_out{nullptr};
  const Waypoint* prev_wpt{nullptr};
  bool header_written{false};

  OptionString opt_pilot;
  OptionString opt_aircrafttype;
  OptionString opt_aircraftid;

  QVector<arglist_t> gac_args = {
    {
      "pilot", &opt_pilot, "Pilot name for the HPPLT header record",
      "UNKNOWN", ARGTYPE_STRING, ARG_NOMINMAX, nullptr
    },
    {
      "aircrafttype", &opt_aircrafttype, "Aircraft type for the HPGTY header record",
      "UNKNOWN", ARGTYPE_STRING, ARG_NOMINMAX, nullptr
    },
    {
      "aircraftid", &opt_aircraftid, "Aircraft registration for the HPGID header record",
      "UNKNOWN", ARGTYPE_STRING, ARG_NOMINMAX, nullptr
    },
  };
};
#endif // GAC_H_INCLUDED_
