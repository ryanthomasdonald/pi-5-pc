/* places.h - time zones and countries, for hub-settings. */
#ifndef HUB_PLACES_H
#define HUB_PLACES_H

typedef struct { const char *name, *value; } place;

/* The rules as the C library takes them (TZ): from the time zone data of 2026. */
static const place ZONES[] = {
    { "UTC", "UTC0" },
    { "HAWAII", "HST10" },
    { "ALASKA", "AKST9AKDT,M3.2.0,M11.1.0" },
    { "US PACIFIC: LOS ANGELES, SEATTLE", "PST8PDT,M3.2.0,M11.1.0" },
    { "US ARIZONA: PHOENIX", "MST7" },
    { "US MOUNTAIN: DENVER", "MST7MDT,M3.2.0,M11.1.0" },
    { "US CENTRAL: CHICAGO, DALLAS", "CST6CDT,M3.2.0,M11.1.0" },
    { "US EASTERN: NEW YORK, TORONTO", "EST5EDT,M3.2.0,M11.1.0" },
    { "CANADA ATLANTIC: HALIFAX", "AST4ADT,M3.2.0,M11.1.0" },
    { "NEWFOUNDLAND", "NST3:30NDT,M3.2.0,M11.1.0" },
    { "MEXICO CITY, COSTA RICA, SASKATCHEWAN", "CST6" },
    { "COLOMBIA, PERU, PANAMA", "<-05>5" },
    { "VENEZUELA, BOLIVIA, PUERTO RICO", "<-04>4" },
    { "CHILE", "<-04>4<-03>,M9.1.6/24,M4.1.6/24" },
    { "ARGENTINA, BRAZIL: SAO PAULO", "<-03>3" },
    { "AZORES", "<-01>1<+00>,M3.5.0/0,M10.5.0/1" },
    { "UK, IRELAND, PORTUGAL", "GMT0BST,M3.5.0/1,M10.5.0" },
    { "ICELAND, GHANA", "GMT0" },
    { "CENTRAL EUROPE: BERLIN, PARIS, ROME", "CET-1CEST,M3.5.0,M10.5.0/3" },
    { "NIGERIA, WEST AFRICA", "WAT-1" },
    { "EASTERN EUROPE: ATHENS, HELSINKI, KYIV", "EET-2EEST,M3.5.0/3,M10.5.0/4" },
    { "SOUTH AFRICA", "SAST-2" },
    { "EGYPT", "EET-2EEST,M4.5.5/0,M10.5.4/24" },
    { "ISRAEL", "IST-2IDT,M3.4.4/26,M10.5.0" },
    { "TURKEY, SAUDI ARABIA", "<+03>-3" },
    { "KENYA, EAST AFRICA", "EAT-3" },
    { "MOSCOW", "MSK-3" },
    { "UNITED ARAB EMIRATES", "<+04>-4" },
    { "IRAN", "<+0330>-3:30" },
    { "PAKISTAN", "PKT-5" },
    { "INDIA", "IST-5:30" },
    { "NEPAL", "<+0545>-5:45" },
    { "BANGLADESH", "<+06>-6" },
    { "THAILAND, VIETNAM", "<+07>-7" },
    { "INDONESIA: JAKARTA", "WIB-7" },
    { "CHINA, HONG KONG, TAIWAN", "CST-8" },
    { "SINGAPORE, MALAYSIA", "<+08>-8" },
    { "PHILIPPINES", "PST-8" },
    { "WESTERN AUSTRALIA: PERTH", "AWST-8" },
    { "JAPAN", "JST-9" },
    { "KOREA", "KST-9" },
    { "NORTHERN TERRITORY: DARWIN", "ACST-9:30" },
    { "SOUTH AUSTRALIA: ADELAIDE", "ACST-9:30ACDT,M10.1.0,M4.1.0/3" },
    { "QUEENSLAND: BRISBANE", "AEST-10" },
    { "SYDNEY, MELBOURNE, HOBART", "AEST-10AEDT,M10.1.0,M4.1.0/3" },
    { "NEW ZEALAND", "NZST-12NZDT,M9.5.0,M4.1.0/3" },
};

/* For the Wi-Fi's channels */
static const place COUNTRIES[] = {
    { "ARGENTINA", "AR" }, { "AUSTRALIA", "AU" }, { "AUSTRIA", "AT" }, { "BANGLADESH", "BD" },
    { "BELGIUM", "BE" }, { "BRAZIL", "BR" }, { "BULGARIA", "BG" }, { "CANADA", "CA" }, { "CHILE", "CL" },
    { "CHINA", "CN" }, { "COLOMBIA", "CO" }, { "COSTA RICA", "CR" }, { "CROATIA", "HR" }, { "CYPRUS", "CY" },
    { "CZECHIA", "CZ" }, { "DENMARK", "DK" }, { "EGYPT", "EG" }, { "ESTONIA", "EE" }, { "FINLAND", "FI" },
    { "FRANCE", "FR" }, { "GERMANY", "DE" }, { "GREECE", "GR" }, { "HONG KONG", "HK" }, { "HUNGARY", "HU" },
    { "ICELAND", "IS" }, { "INDIA", "IN" }, { "INDONESIA", "ID" }, { "IRELAND", "IE" }, { "ISRAEL", "IL" },
    { "ITALY", "IT" }, { "JAPAN", "JP" }, { "KENYA", "KE" }, { "KOREA", "KR" }, { "LATVIA", "LV" },
    { "LITHUANIA", "LT" }, { "LUXEMBOURG", "LU" }, { "MALAYSIA", "MY" }, { "MALTA", "MT" }, { "MEXICO", "MX" },
    { "NEPAL", "NP" }, { "NETHERLANDS", "NL" }, { "NEW ZEALAND", "NZ" }, { "NIGERIA", "NG" }, { "NORWAY", "NO" },
    { "PAKISTAN", "PK" }, { "PANAMA", "PA" }, { "PERU", "PE" }, { "PHILIPPINES", "PH" }, { "POLAND", "PL" },
    { "PORTUGAL", "PT" }, { "PUERTO RICO", "PR" }, { "ROMANIA", "RO" }, { "SAUDI ARABIA", "SA" },
    { "SERBIA", "RS" }, { "SINGAPORE", "SG" }, { "SLOVAKIA", "SK" }, { "SLOVENIA", "SI" },
    { "SOUTH AFRICA", "ZA" }, { "SPAIN", "ES" }, { "SWEDEN", "SE" }, { "SWITZERLAND", "CH" },
    { "TAIWAN", "TW" }, { "THAILAND", "TH" }, { "TURKEY", "TR" }, { "UKRAINE", "UA" },
    { "UNITED ARAB EMIRATES", "AE" }, { "UNITED KINGDOM", "GB" }, { "UNITED STATES", "US" },
    { "URUGUAY", "UY" }, { "VIETNAM", "VN" },
};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

#endif
