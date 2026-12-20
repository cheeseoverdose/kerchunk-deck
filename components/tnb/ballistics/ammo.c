// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// The factory loads (ammo.h). Sources: the Gun City NZ product pages (stock, and most BCs and velocities); where a page
// gives no BC, the bullet maker's published figure for the same bullet (marked "BC: bullet maker"), the ammunition
// maker's own (marked "BC: maker"), or the one its published 50 yd velocity takes in standard air (marked "BC: from
// 50 yd"); the velocity where the page gives none from the ammunition maker (marked "MV: maker"). H&N's BCs from
// hn-sport.de. Pistol loads: their maker's test barrel (4 to 6 in). The US .50 M8 armor-piercing incendiary (asked for
// by name): the Army's 622.5 gr at 2910 fps (from a machine gun's 45 in barrel), and the G1 BC of 0.663 shooters
// give it
#include "ammo.h"
#include "ballistics.h"

const char *const ammo_cal_names[AMMO_CALS] = {
	[AMMO_CAL_65CM] = "6.5 Creedmoor", [AMMO_CAL_65PRC] = "6.5 PRC", [AMMO_CAL_7PRC] = "7mm PRC",
	[AMMO_CAL_243] = ".243 Win", [AMMO_CAL_270] = ".270 Win", [AMMO_CAL_308] = ".308 Win",
	[AMMO_CAL_223] = ".223 Rem", [AMMO_CAL_338LM] = ".338 Lapua Mag", [AMMO_CAL_300BLK] = ".300 Blackout",
	[AMMO_CAL_22AIR] = ".22 air (H&N)", [AMMO_CAL_50BMG] = ".50 BMG", [AMMO_CAL_9MM] = "9mm Luger",
	[AMMO_CAL_45ACP] = ".45 ACP", [AMMO_CAL_22LR] = ".22 LR", [AMMO_CAL_22WMR] = ".22 WMR",
	[AMMO_CAL_17HMR] = ".17 HMR",
};

const ammo_t ammo_loads[AMMO_COUNT] = {
	{ "Hornady 143 ELD-X PH", AMMO_CAL_65CM, BALL_G1, 6200, 8230, 1430 },
	{ "Hornady 147 ELD Match", AMMO_CAL_65CM, BALL_G1, 6970, 8214, 1470 },
	{ "Hornady 140 ELD Match", AMMO_CAL_65CM, BALL_G1, 6100, 8260, 1400 },
	{ "Norma 143 Bondstrike", AMMO_CAL_65CM, BALL_G7, 3130, 8348, 1430 },
	{ "Norma 130 Golden Target", AMMO_CAL_65CM, BALL_G7, 2940, 8690, 1300 },
	{ "Norma 140 Tipstrike", AMMO_CAL_65CM, BALL_G1, 4280, 8001, 1400 },
	{ "Sako 140 Gamehead SP", AMMO_CAL_65CM, BALL_G1, 4710, 8352, 1400 },
	{ "Sako 140 Gamehead Pro", AMMO_CAL_65CM, BALL_G1, 5460, 8099, 1400 },
	{ "Fiocchi 140 MatchKing", AMMO_CAL_65CM, BALL_G1, 5350, 8199, 1400 },	// BC: bullet maker
	{ "Fiocchi 129 SST", AMMO_CAL_65CM, BALL_G1, 4850, 8656, 1290 },
	{ "S&B 140 SP", AMMO_CAL_65CM, BALL_G7, 2100, 8099, 1400 },	// BC: bullet maker
	{ "Winchester 140 Match", AMMO_CAL_65CM, BALL_G1, 5800, 8260, 1400 },
	{ "Hornady 143 ELD-X PH", AMMO_CAL_65PRC, BALL_G1, 6200, 9022, 1430 },	// BC: bullet maker
	{ "Hornady 147 ELD Match", AMMO_CAL_65PRC, BALL_G7, 3510, 8870, 1470 },
	{ "Hornady 129 AW Tipped", AMMO_CAL_65PRC, BALL_G1, 4850, 9510, 1290 },
	{ "Norma 143 Bondstrike", AMMO_CAL_65PRC, BALL_G1, 6290, 9001, 1430 },
	{ "Win. 140 MatchKing", AMMO_CAL_65PRC, BALL_G1, 5350, 9235, 1400 },	// BC: bullet maker
	{ "Hornady 175 ELD-X PH", AMMO_CAL_7PRC, BALL_G7, 3470, 9144, 1750 },
	{ "Hornady 180 ELD Match", AMMO_CAL_7PRC, BALL_G7, 4010, 9068, 1800 },
	{ "Norma 165 Bondstrike", AMMO_CAL_7PRC, BALL_G7, 3130, 9199, 1650 },
	{ "Winchester 100 Power Pt", AMMO_CAL_243, BALL_G1, 3560, 9022, 1000 },
	{ "Win. 55 Ballistic Silver", AMMO_CAL_243, BALL_G1, 2760, 11918, 550 },
	{ "Norma 100 Whitetail SP", AMMO_CAL_243, BALL_G1, 2570, 9001, 1000 },
	{ "S&B 95 PTS", AMMO_CAL_243, BALL_G7, 1860, 8851, 950 },
	{ "Hornady 145 ELD-X PH", AMMO_CAL_270, BALL_G1, 5360, 9053, 1450 },
	{ "Hornady 130 SST Superf.", AMMO_CAL_270, BALL_G1, 4600, 9754, 1300 },	// BC: bullet maker
	{ "Hornady 130 AW Tipped", AMMO_CAL_270, BALL_G1, 4600, 9296, 1300 },
	{ "Federal 130 Power-Shok", AMMO_CAL_270, BALL_G1, 3720, 9327, 1300 },
	{ "Winchester 150 Power Pt", AMMO_CAL_270, BALL_G1, 3440, 8687, 1500 },
	{ "Win. 130 Deer Season XP", AMMO_CAL_270, BALL_G1, 4500, 9327, 1300 },
	{ "Norma 130 Whitetail SP", AMMO_CAL_270, BALL_G1, 3590, 9299, 1300 },
	{ "Norma 140 Tipstrike", AMMO_CAL_270, BALL_G1, 4800, 9299, 1400 },
	{ "Sako 130 Gamehead SP", AMMO_CAL_270, BALL_G1, 4100, 9251, 1300 },
	{ "Sako 140 Gamehead Pro", AMMO_CAL_270, BALL_G1, 4870, 8900, 1400 },
	{ "Sako 120 Powerhead Blade", AMMO_CAL_270, BALL_G1, 3400, 9601, 1200 },
	{ "Fiocchi 130 EPN", AMMO_CAL_270, BALL_G1, 4600, 8998, 1300 },
	{ "Hornady 178 ELD-X PH", AMMO_CAL_308, BALL_G1, 5350, 7925, 1780 },
	{ "Hornady 150 SST Superf.", AMMO_CAL_308, BALL_G1, 4150, 9144, 1500 },
	{ "Hornady 150 AW Tipped", AMMO_CAL_308, BALL_G1, 4150, 8565, 1500 },	// BC: bullet maker
	{ "Winchester 180 Power Pt", AMMO_CAL_308, BALL_G1, 3820, 7986, 1800 },
	{ "Win. 150 Deer Season XP", AMMO_CAL_308, BALL_G1, 3920, 8595, 1500 },
	{ "Norma 180 Bondstrike", AMMO_CAL_308, BALL_G1, 6150, 8001, 1800 },
	{ "Norma 150 Whitetail SP", AMMO_CAL_308, BALL_G1, 2740, 8501, 1500 },
	{ "Sako 175 TRG HPBT", AMMO_CAL_308, BALL_G1, 4900, 7986, 1750 },
	{ "Sako 150 Gamehead SP", AMMO_CAL_308, BALL_G1, 3040, 8699, 1500 },
	{ "Sako 123 Gamehead SP", AMMO_CAL_308, BALL_G1, 3200, 9199, 1230 },
	{ "Sako 150 Gamehead Pro", AMMO_CAL_308, BALL_G1, 4430, 8699, 1500 },
	{ "Sako 165 Gamehead Pro", AMMO_CAL_308, BALL_G1, 5070, 8150, 1650 },
	{ "Sako 162 Powerhead Blade", AMMO_CAL_308, BALL_G1, 3900, 8150, 1620 },
	{ "Sako 150 Super Hammerh.", AMMO_CAL_308, BALL_G1, 3420, 7599, 1500 },
	{ "Sako 180 Super Hammerh.", AMMO_CAL_308, BALL_G1, 4210, 7599, 1800 },
	{ "Fiocchi 147 FMJ", AMMO_CAL_308, BALL_G1, 3970, 8199, 1470 },
	{ "Fiocchi 150 Classic SP", AMMO_CAL_308, BALL_G1, 3490, 8501, 1500 },
	{ "Fiocchi 150 SST", AMMO_CAL_308, BALL_G1, 4150, 8717, 1500 },	// BC: bullet maker
	{ "Fiocchi 165 GameKing", AMMO_CAL_308, BALL_G7, 2130, 8291, 1650 },
	{ "Fiocchi 168 MatchKing", AMMO_CAL_308, BALL_G1, 4620, 8400, 1680 },	// BC: bullet maker
	{ "Fiocchi 175 MatchKing", AMMO_CAL_308, BALL_G1, 5050, 7925, 1750 },
	{ "Fiocchi 200 FMJ subsonic", AMMO_CAL_308, BALL_G1, 4100, 3197, 2000 },
	{ "S&B 147 FMJ", AMMO_CAL_308, BALL_G7, 2040, 8501, 1470 },
	{ "S&B 200 FMJ subsonic", AMMO_CAL_308, BALL_G7, 2420, 3139, 2000 },
	{ "Hornady 75 BTHP Match", AMMO_CAL_223, BALL_G1, 3950, 8504, 750 },
	{ "Winchester 64 Power Pt", AMMO_CAL_223, BALL_G1, 2510, 9205, 640 },
	{ "Winchester 55 SP", AMMO_CAL_223, BALL_G1, 1970, 9876, 550 },
	{ "Norma 55 Tipstrike", AMMO_CAL_223, BALL_G1, 2450, 9799, 550 },
	{ "Sako 55 Gamehead SP", AMMO_CAL_223, BALL_G1, 2020, 9650, 550 },
	{ "S&B 55 SP", AMMO_CAL_223, BALL_G7, 1020, 10058, 550 },
	{ "S&B 69 FMJ", AMMO_CAL_223, BALL_G7, 1890, 8800, 690 },
	{ "S&B 77 HPBT Match", AMMO_CAL_223, BALL_G7, 1930, 8611, 770 },
	{ "Fiocchi 50 V-Max", AMMO_CAL_223, BALL_G1, 2420, 10000, 500 },
	{ "Fiocchi 55 V-Max", AMMO_CAL_223, BALL_G1, 2550, 9799, 550 },
	{ "Fiocchi 60 V-Max", AMMO_CAL_223, BALL_G1, 2650, 9199, 600 },
	{ "Fiocchi 55 SP", AMMO_CAL_223, BALL_G1, 2350, 9851, 550 },
	{ "Fiocchi 55 FMJ", AMMO_CAL_223, BALL_G1, 2480, 9799, 550 },
	{ "Fiocchi 50 FMJ-HP", AMMO_CAL_223, BALL_G1, 1950, 10199, 500 },
	{ "Fiocchi 62 FMJ Duty", AMMO_CAL_223, BALL_G1, 3070, 9144, 620 },
	{ "Fiocchi 62 ZP HP", AMMO_CAL_223, BALL_G7, 990, 9299, 620 },
	{ "Fiocchi 69 MatchKing", AMMO_CAL_223, BALL_G7, 1690, 8400, 690 },
	{ "Hornady 285 ELD Match", AMMO_CAL_338LM, BALL_G1, 7890, 8367, 2850 },
	{ "Hornady 270 ELD-X PH", AMMO_CAL_338LM, BALL_G1, 7570, 8534, 2700 },
	{ "Sako 300 TRG HPBT", AMMO_CAL_338LM, BALL_G1, 7680, 8397, 3000 },
	{ "Hornady 110 V-Max", AMMO_CAL_300BLK, BALL_G1, 2900, 7239, 1100 },
	{ "Hornady 190 Sub-X subs.", AMMO_CAL_300BLK, BALL_G1, 4370, 3200, 1900 },
	{ "Hornady 208 A-Max subs.", AMMO_CAL_300BLK, BALL_G1, 6480, 3109, 2080 },
	{ "Fiocchi 147 FMJ", AMMO_CAL_300BLK, BALL_G1, 4100, 5800, 1470 },
	{ "H&N Baracuda 18", AMMO_CAL_22AIR, BALL_G1, 290, 0, 181 },
	{ "H&N Baracuda", AMMO_CAL_22AIR, BALL_G1, 390, 0, 211 },
	{ "H&N Baracuda Match", AMMO_CAL_22AIR, BALL_G1, 390, 0, 211 },
	{ "H&N Baracuda Power", AMMO_CAL_22AIR, BALL_G1, 440, 0, 211 },
	{ "H&N Baracuda Hunter Ext.", AMMO_CAL_22AIR, BALL_G1, 270, 0, 185 },
	{ "H&N Crow Magnum", AMMO_CAL_22AIR, BALL_G1, 220, 0, 182 },
	{ "H&N Field Target Trophy", AMMO_CAL_22AIR, BALL_G1, 190, 0, 147 },
	{ "H&N Hornet", AMMO_CAL_22AIR, BALL_G1, 210, 0, 162 },
	{ "H&N Silver Point", AMMO_CAL_22AIR, BALL_G1, 160, 0, 171 },
	{ "H&N Terminator", AMMO_CAL_22AIR, BALL_G1, 200, 0, 164 },
	{ "H&N Rabbit Magnum II", AMMO_CAL_22AIR, BALL_G1, 360, 0, 253 },
	{ "H&N Slug HP 21", AMMO_CAL_22AIR, BALL_G1, 910, 0, 210 },
	{ "H&N Slug HP II 25", AMMO_CAL_22AIR, BALL_G1, 1000, 0, 250 },
	{ "H&N Precision Slug .217", AMMO_CAL_22AIR, BALL_G1, 1400, 0, 330 },
	{ "H&N Precision Slug .218", AMMO_CAL_22AIR, BALL_G1, 1400, 0, 330 },
	{ "H&N Heavy Slug 36", AMMO_CAL_22AIR, BALL_G1, 1090, 0, 360 },
	{ "H&N Heavy Slug 40", AMMO_CAL_22AIR, BALL_G1, 1160, 0, 400 },
	{ "Hornady 750 A-MAX Match", AMMO_CAL_50BMG, BALL_G1, 10500, 8595, 7500 },
	{ "US M8 API", AMMO_CAL_50BMG, BALL_G1, 6630, 8870, 6225 },	// military: 622.5 gr at 2910 fps; BC: shooters'
	{ "Fiocchi 115 FMJ", AMMO_CAL_9MM, BALL_G1, 1580, 3801, 1150 },	// BC: maker (its US line's 115 FMJ)
	{ "Fiocchi 124 FMJ", AMMO_CAL_9MM, BALL_G1, 1480, 3505, 1240 },	// BC: maker
	{ "Fiocchi 158 FMJ subs.", AMMO_CAL_9MM, BALL_G1, 1590, 2865, 1580 },	// BC: maker
	{ "S&B 115 FMJ", AMMO_CAL_9MM, BALL_G1, 1160, 3900, 1150 },		// BC, MV: maker
	{ "S&B 124 FMJ", AMMO_CAL_9MM, BALL_G1, 1520, 3570, 1240 },		// BC: maker
	{ "S&B 124 JHP", AMMO_CAL_9MM, BALL_G1, 1960, 3660, 1240 },		// BC, MV: maker
	{ "S&B 150 FMJ subs.", AMMO_CAL_9MM, BALL_G1, 3180, 3050, 1500 },	// BC, MV: maker
	{ "Winchester 115 FMJ", AMMO_CAL_9MM, BALL_G1, 1450, 3627, 1150 },	// BC: from 50 yd (1071 fps)
	{ "Winchester 147 JHP", AMMO_CAL_9MM, BALL_G1, 2040, 3018, 1470 },	// BC: from 50 yd (945 fps)
	{ "Hornady 147 XTP subs.", AMMO_CAL_9MM, BALL_G1, 2120, 2972, 1470 },
	{ "S&B 230 FMJ", AMMO_CAL_45ACP, BALL_G1, 2130, 2600, 2300 },		// BC: maker
	{ "Fiocchi 230 FMJ", AMMO_CAL_45ACP, BALL_G1, 1840, 2621, 2300 },	// BC: maker
	// CCI rimfire: the BCs from its 50 yd velocities (each gives its 100 yd one within 6 fps) unless marked
	{ "CCI Std Velocity 40 LRN", AMMO_CAL_22LR, BALL_G1, 1240, 3261, 400 },
	{ "CCI Subsonic 40 HP", AMMO_CAL_22LR, BALL_G1, 1240, 3200, 400 },
	{ "CCI Stinger 32 HP", AMMO_CAL_22LR, BALL_G1, 840, 4999, 320 },		// BC: maker
	{ "CCI Velocitor 40 HP", AMMO_CAL_22LR, BALL_G1, 1280, 4374, 400 },
	{ "CCI Mini-Mag 36 HP", AMMO_CAL_22LR, BALL_G1, 1280, 3840, 360 },
	{ "CCI Mini-Mag 40 Seg. HP", AMMO_CAL_22LR, BALL_G1, 1330, 3764, 400 },
	{ "CCI Subsonic 40 Seg. HP", AMMO_CAL_22LR, BALL_G1, 1330, 3200, 400 },	// BC: the Mini-Mag's segmented bullet
	{ "CCI Quiet-22 40 LRN", AMMO_CAL_22LR, BALL_G1, 1240, 2164, 400 },
	{ "CCI Quiet-22 40 Seg. HP", AMMO_CAL_22LR, BALL_G1, 1240, 2164, 400 },
	{ "CCI Suppressor 45 HP", AMMO_CAL_22LR, BALL_G1, 1290, 2957, 450 },
	{ "CCI Suppressor Max 45 Seg.", AMMO_CAL_22LR, BALL_G1, 1290, 2957, 450 },
	{ "CCI Uppercut 32 JHP", AMMO_CAL_22LR, BALL_G1, 1000, 2896, 320 },	// BC: from 25 yd (910 fps)
	{ "CCI 22 Short 27 HP", AMMO_CAL_22LR, BALL_G1, 830, 3368, 270 },		// a 22 Short, in the same bore
	{ "CCI Maxi-Mag 40 JHP", AMMO_CAL_22WMR, BALL_G1, 1170, 5715, 400 },
	{ "CCI Maxi-Mag 40 Meat Eater", AMMO_CAL_22WMR, BALL_G1, 1170, 5715, 400 },	// the Maxi-Mag 40 JHP's figures
	{ "CCI Maxi-Mag +V 30 JHP", AMMO_CAL_22WMR, BALL_G1, 840, 6706, 300 },	// BC: maker
	{ "CCI V-Max 30", AMMO_CAL_22WMR, BALL_G1, 1170, 6706, 300 },
	{ "CCI GamePoint 40 JSP", AMMO_CAL_22WMR, BALL_G1, 1360, 5715, 400 },
	{ "CCI V-Max 17", AMMO_CAL_17HMR, BALL_G1, 1300, 7772, 170 },
	{ "CCI GamePoint 20 JSP", AMMO_CAL_17HMR, BALL_G1, 1270, 7239, 200 },
	{ "CCI VNT 17", AMMO_CAL_17HMR, BALL_G1, 1490, 8077, 170 },
};

uint8_t ammo_first(uint8_t cal, uint8_t *n)
{
	uint8_t i = 0, k;
	while (i < AMMO_COUNT && ammo_loads[i].cal != cal)
		i++;
	for (k = i; k < AMMO_COUNT && ammo_loads[k].cal == cal; k++)
		;
	*n = (uint8_t)(k - i);
	return i;
}
