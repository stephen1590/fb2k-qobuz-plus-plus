// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Carl Kittelberger <icedream@icedream.pw>
// SPDX-FileCopyrightText: 2026 yasudaz <https://github.com/yasudaz>

#pragma once

// ---- Control / dialog resource IDs -----------------------------------------
#define IDD_QOBUZ_SEARCH    1001
#define IDC_SEARCH_EDIT     1002
#define IDC_SEARCH_BTN      1003
#define IDC_RESULTS_LIST    1004
#define IDC_CLOSE_BTN       1007
#define IDC_TYPE_TRACKS     1008
#define IDC_TYPE_ALBUMS     1009
#define IDC_STATUS_TEXT     1010

// What to search Qobuz for
#define IDC_SEARCH_LBL_KEYS   1095
#define IDC_SEARCH_LBL_ARTIST 1096
#define IDC_SEARCH_LBL_TITLE  1097
#define IDC_SEARCH_LBL_LABEL  1098
#define IDC_SEARCH_HEADING   1100
#define IDC_SEARCH_ARTIST    1101
#define IDC_SEARCH_TITLE     1102
#define IDC_SEARCH_LABEL     1103
#define IDC_FILTER_TOGGLE    1104

// Panel that narrows the loaded results. Shown and hidden as the range FIRST..LAST.
#define IDC_FILTER_FIRST     1110
#define IDC_FILTER_TEXT      1111
#define IDC_FILTER_GENRE     1112
#define IDC_FILTER_LABEL     1113
#define IDC_FILTER_YEAR_FROM 1114
#define IDC_FILTER_YEAR_TO   1115
#define IDC_FILTER_QUALITY   1116
#define IDC_FILTER_CLEAR     1117
#define IDC_FILTER_LBL_TEXT  1118
#define IDC_FILTER_LBL_GENRE 1119
#define IDC_FILTER_LBL_LABEL 1120
#define IDC_FILTER_LBL_YEAR  1121
#define IDC_FILTER_LBL_TO    1122
#define IDC_FILTER_LBL_QUAL  1123
#define IDC_FILTER_LAST      1123

// Preferences dialog
#define IDD_QOBUZ_PREFS     1020
#define IDC_PREFS_AUTH_EDIT 1021
#define IDC_PREFS_QUAL_CMB  1022
#define IDC_PREFS_APPID_EDT 1023
#define IDC_PREFS_SECRET_EDT 1024
#define IDC_PREFS_LIMIT_EDT  1025
#define IDC_PREFS_LOG_CHK    1161

// Library settings
#define IDD_QOBUZ_LIBRARY   1130
#define IDC_LIB_FOLDER      1131
#define IDC_LIB_BROWSE      1132
#define IDC_LIB_STRUCTURE   1133
#define IDC_LIB_EXAMPLE     1134
#define IDC_LIB_REBUILD     1135
#define IDC_LIB_REFRESH     1136
#define IDC_LIB_RESULT      1137
#define IDC_LIB_SYNC        1138
#define IDC_LIB_ALBUMS      1139
#define IDC_LIB_ARTISTS     1140
#define IDC_LIB_SONGS       1141
#define IDC_LIB_STATUS      1143

#define IDD_QOBUZ_REPORTS   1150
#define IDC_REP_STARTS      1151
#define IDC_REP_LENGTHS     1152
#define IDC_REP_STATUS      1153

// Action buttons, the same in every window. Action in qobuz_catalog.h sets the first ones, one id each and in its order.
#define IDC_ACTION_FIRST    1170
#define IDC_ACTION_PLAYLIST 1170
#define IDC_ACTION_PLAY     1171
#define IDC_ACTION_LIBRARY  1172
#define IDC_ACTION_ALBUM    1177
#define IDC_ACTION_ART      1178
#define IDC_ACTION_WEB      1179
#define IDC_ACTION_HEART    1190
#define IDC_ACTION_MORE     1191

// Album Info dialog
#define IDD_QOBUZ_ALBUM_INFO         1030
#define IDC_ALBUM_INFO_TITLE         1031
#define IDC_ALBUM_INFO_ARTIST        1032
#define IDC_ALBUM_INFO_COMPOSER      1033
#define IDC_ALBUM_INFO_LABEL         1034
#define IDC_ALBUM_INFO_GENRE         1035
#define IDC_ALBUM_INFO_RELEASE_DATE  1036
#define IDC_ALBUM_INFO_UPC           1037
#define IDC_ALBUM_INFO_SPECS         1038
#define IDC_ALBUM_INFO_TRACKS_DUR    1039
#define IDC_ALBUM_INFO_COPYRIGHT     1040
#define IDC_ALBUM_INFO_CREDITS       1041
#define IDC_ALBUM_INFO_DESC          1042
#define IDC_ALBUM_INFO_TRACKS        1043
#define IDC_ALBUM_INFO_ART           1045
#define IDC_ALBUM_INFO_DESC_HTML     1046
#define IDC_ALBUM_INFO_LBL_TITLE         1080
#define IDC_ALBUM_INFO_LBL_ARTIST        1081
#define IDC_ALBUM_INFO_LBL_COMPOSER      1082
#define IDC_ALBUM_INFO_LBL_LABEL         1083
#define IDC_ALBUM_INFO_LBL_GENRE         1084
#define IDC_ALBUM_INFO_LBL_RELEASE_DATE  1085
#define IDC_ALBUM_INFO_LBL_UPC           1086
#define IDC_ALBUM_INFO_LBL_SPECS         1087
#define IDC_ALBUM_INFO_LBL_TRACKS_DUR    1088
#define IDC_ALBUM_INFO_LBL_COPYRIGHT     1089
#define IDC_ALBUM_INFO_LBL_CREDITS       1090
#define IDC_ALBUM_INFO_LBL_DESC          1091

// Track Info dialog
#define IDD_QOBUZ_TRACK_INFO         1050
#define IDC_TRACK_INFO_TITLE         1051
#define IDC_TRACK_INFO_ARTIST        1052
#define IDC_TRACK_INFO_COMPOSER      1053
#define IDC_TRACK_INFO_WORK          1054
#define IDC_TRACK_INFO_ALBUM         1055
#define IDC_TRACK_INFO_LABEL         1056
#define IDC_TRACK_INFO_GENRE         1057
#define IDC_TRACK_INFO_RELEASE_DATE  1058
#define IDC_TRACK_INFO_ISRC          1059
#define IDC_TRACK_INFO_UPC           1060
#define IDC_TRACK_INFO_SPECS         1061
#define IDC_TRACK_INFO_TRACK_DISC    1062
#define IDC_TRACK_INFO_REPLAYGAIN    1063
#define IDC_TRACK_INFO_COPYRIGHT     1064
#define IDC_TRACK_INFO_PERFORMERS    1065

// Art Viewer dialog
#define IDD_QOBUZ_ART_VIEWER         1070
#define IDC_ART_VIEWER_IMAGE         1071
