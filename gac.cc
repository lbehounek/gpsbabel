/*
    Support for FAI GAC precision flying GPS recordings.

    GAC is an IGC-like line-based text format consumed by the scoring
    software used at FAI General Aviation Commission precision flying and
    rally flying competitions (FlightContest, PrecisWin / AFLOS ecosystem).
    It is produced natively by BeHeTec AFLOS competition loggers.

    Write-only: converts tracks into a GAC flight recording so training
    flights logged with ordinary GPS devices or phone apps can be scored.

    The emitted records mirror real AFLOS logger files:

      ABHT000:000_1                  logger identification (synthetic)
      HFDTE<DDMMYY>                  date of the first fix
      HPPLTPILOT:<pilot>             pilot, aircraft type, registration
      HPGTYAIRCRAFTTYPE:<type>
      HPGIDAIRCRAFTID:<id>
      HFDTM100GPSDATUM:WGS84
      HFRFWFIRMWAREVERSION:GPSBabel
      HFRHWHARDWAREVERSION:UNKNOWN
      HFFTYFRTYPE:GPSBabel,GAC writer
      HFGPS:UNKNOWN                  (trailing space matches AFLOS output)
      I033639GSP4042TRT4346FXA       B record extension definition
      B<HHMMSS><DDMMmmm[NS]><DDDMMmmm[EW]>A99999<AAAAA><GGGG><TTT>9999
      ...
      G...                           security record (placeholder)

    B record fields beyond the IGC-style time/coordinates: pressure
    altitude is always 99999 (no barometric sensor), GNSS altitude is in
    FEET, ground speed (GSP) in tenths of KNOTS, true track (TRT) in
    degrees, fix accuracy (FXA) is the 9999 "not available" sentinel.
    Lines are CRLF-terminated.

    Real loggers close the file with a cryptographic G security record;
    a converter cannot produce a valid one, so an openly-invalid
    placeholder is written instead (as the IGC writer does).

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

#include "gac.h"

#include <algorithm>            // for clamp
#include <cmath>                // for lround
#include <cstdlib>              // for ldiv, ldiv_t, labs

#include <QByteArray>           // for QByteArray
#include <QString>              // for QString

#include "defs.h"
#include "gbfile.h"             // for gbfprintf, gbfputs, gbfopen, gbfclose
#include "src/core/datetime.h"  // for DateTime


/*************************************************
 * GAC string formatting functions
 * These mirror the IGC implementations (igc.cc); the wire encoding of
 * time and coordinates is identical between the two formats.
 */

QByteArray GacFormat::latlon2str(const Waypoint* wpt)
{
  // lround: halfway cases rounded away from zero, consistently across
  // implementations (see igc.cc for rationale).
  long lat_milliminutes = lround(wpt->latitude * 60000.0);
  long lon_milliminutes = lround(wpt->longitude * 60000.0);
  char lat_hemi = lat_milliminutes < 0 ? 'S' : 'N';
  char lon_hemi = lon_milliminutes < 0 ? 'W' : 'E';
  ldiv_t lat_digits = ldiv(labs(lat_milliminutes), 60000L);
  ldiv_t lon_digits = ldiv(labs(lon_milliminutes), 60000L);

  char str[18];
  if (snprintf(str, sizeof(str), "%02ld%05ld%c%03ld%05ld%c",
               lat_digits.quot, lat_digits.rem, lat_hemi, lon_digits.quot, lon_digits.rem, lon_hemi) != 17) {
    gbFatal("Bad waypoint format '%s'\n", str);
  }
  return str;
}

QByteArray GacFormat::date2str(const gpsbabel::DateTime& dt)
{
  QByteArray str = dt.toUTC().toString(u"ddMMyy").toUtf8();
  if (str.size() != 6) {
    gbFatal("Bad date format '%s'\n", str.constData());
  }
  return str;
}

QByteArray GacFormat::tod2str(const gpsbabel::DateTime& tod)
{
  QByteArray str = tod.toUTC().toString(u"hhmmss").toUtf8();
  if (str.size() != 6) {
    gbFatal("Bad time of day format '%s'\n", str.constData());
  }
  return str;
}

/*
 * Write header records.
 * The record sequence matches AFLOS competition logger files, which the
 * strictest scoring software parsers expect.
 */
void GacFormat::wr_header(const gpsbabel::DateTime& date)
{
  gbfputs("ABHT000:000_1\r\n", file_out);
  gbfprintf(file_out, "HFDTE%s\r\n", date2str(date).constData());
  gbfprintf(file_out, "HPPLTPILOT:%s\r\n", CSTR(opt_pilot.get()));
  gbfprintf(file_out, "HPGTYAIRCRAFTTYPE:%s\r\n", CSTR(opt_aircrafttype.get()));
  gbfprintf(file_out, "HPGIDAIRCRAFTID:%s\r\n", CSTR(opt_aircraftid.get()));
  gbfputs("HFDTM100GPSDATUM:WGS84\r\n", file_out);
  gbfputs("HFRFWFIRMWAREVERSION:GPSBabel\r\n", file_out);
  gbfputs("HFRHWHARDWAREVERSION:UNKNOWN\r\n", file_out);
  gbfputs("HFFTYFRTYPE:GPSBabel,GAC writer\r\n", file_out);
  // The trailing space matches AFLOS logger output byte-for-byte.
  gbfputs("HFGPS:UNKNOWN \r\n", file_out);
  gbfputs("I033639GSP4042TRT4346FXA\r\n", file_out);
}

/*
 * Write a single fix record.
 */
void GacFormat::wr_fix_record(const Waypoint* wpt)
{
  gpsbabel::DateTime tt = wpt->GetCreationTime();
  if (!tt.isValid()) {
    gbFatal("Bad track timestamp\n");
  }

  // GNSS altitude in feet, clamped to the unsigned 5-digit field.
  long alt_feet = 0;
  if (wpt->altitude != unknown_alt) {
    alt_feet = std::clamp(lround(METERS_TO_FEET(wpt->altitude)), 0L, 99999L);
  }

  // Ground speed in tenths of knots.  Prefer the speed recorded by the
  // device; fall back to the speed made good from the previous fix.
  double speed_mps = 0.0;
  if (wpt->speed_has_value()) {
    speed_mps = wpt->speed_value();
  } else if (prev_wpt != nullptr) {
    speed_mps = waypt_speed(prev_wpt, wpt);
  }
  long gsp = std::clamp(lround(MPS_TO_KNOTS(speed_mps) * 10.0), 0L, 9999L);

  // True track in degrees, likewise device-recorded or made good.
  long trt = 0;
  if (wpt->course_has_value()) {
    trt = lround(wpt->course_value());
  } else if (prev_wpt != nullptr) {
    trt = lround(waypt_course(prev_wpt, wpt));
  }
  trt = ((trt % 360) + 360) % 360;

  gbfprintf(file_out, "B%s%sA99999%05ld%04ld%03ld9999\r\n",
            tod2str(tt).constData(), latlon2str(wpt).constData(),
            alt_feet, gsp, trt);

  prev_wpt = wpt;
}

/*******************************************************************************
* %%%        global callbacks called by gpsbabel main process              %%% *
*******************************************************************************/

void GacFormat::wr_init(const QString& fname)
{
  file_out = gbfopen(fname, "wb");
  prev_wpt = nullptr;
  header_written = false;
}

void GacFormat::wr_deinit()
{
  gbfclose(file_out);
}

void GacFormat::write()
{
  auto track_hdr_lambda = [this](const route_head* rte)->void {
    // Speed/track made good must not bridge the gap between tracks.
    prev_wpt = nullptr;
    if (!header_written) {
      // The header date is that of the first fix record.
      gpsbabel::DateTime date;
      if (!rte->waypoint_list.empty()) {
        date = rte->waypoint_list.front()->GetCreationTime();
      }
      if (!date.isValid()) {
        // During test, creation_time is 0 seconds since epoch.
        date = current_time();
      }
      wr_header(date);
      header_written = true;
    }
  };
  auto track_tlr_lambda = [](const route_head*)->void {};
  auto track_disp_lambda = [this](const Waypoint* waypointp)->void {
    wr_fix_record(waypointp);
  };
  track_disp_all(track_hdr_lambda, track_tlr_lambda, track_disp_lambda);

  if (!header_written) {
    // No tracks at all: still emit a structurally valid (empty) recording.
    wr_header(current_time());
  }

  // Placeholder security record; only a sealed logger can sign a track.
  gbfputs("GGPSBabelSecurityRecordGuaranteedToFailVALIChecks\r\n", file_out);
}
