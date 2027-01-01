// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TLKImporter.h"

#include "ie_stats.h"

#include "Calendar.h"
#include "DialogHandler.h"
#include "Game.h"
#include "Interface.h"
#include "TableMgr.h"

#include "GUI/GameControl.h"
#include "Logging/Logging.h"
#include "Scriptable/Actor.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <tuple>
#include <utility>

using namespace GemRB;

TLKImporter::TLKImporter(void)
{
	if (core->HasFeature(GFFlags::CHARNAMEISGABBER)) {
		charname = -1;
	}

	AutoTable tm = gamedata->LoadTable("gender", true);
	TableMgr::index_t gtcount = 0;
	if (tm) {
		gtcount = tm->GetRowCount();
	}
	for (TableMgr::index_t i = 0; i < gtcount; ++i) {
		ieVariable key = tm->GetRowName(i);

		auto& entry =
			gtmap.emplace(
				     std::piecewise_construct,
				     std::forward_as_tuple(key),
				     std::forward_as_tuple())
				.first->second;
		entry.type = tm->QueryFieldSigned<int>(i, 0);
		entry.male = tm->QueryFieldAsStrRef(i, 1);
		entry.female = tm->QueryFieldAsStrRef(i, 2);
	}
}

TLKImporter::~TLKImporter(void)
{
	delete str;

	CloseAux();
}

void TLKImporter::CloseAux()
{
	OverrideTLK = nullptr;
}

void TLKImporter::OpenAux()
{
	CloseAux();
	OverrideTLK = std::make_unique<CTlkOverride>();
	if (OverrideTLK && !OverrideTLK->Init()) {
		CloseAux();
		Log(ERROR, "TlkImporter", "Cannot open tlk override!");
	}
}

bool TLKImporter::Open(DataStream* stream)
{
	if (stream == nullptr) {
		return false;
	}
	delete str;
	str = stream;
	char Signature[8];
	str->Read(Signature, 8);
	if (strncmp(Signature, "TLK\x20V1\x20\x20", 8) != 0) {
		Log(ERROR, "TLKImporter", "Not a valid TLK File.");
		return false;
	}
	str->ReadWord(Language); // English is 0
	str->ReadDword(StrRefCount);
	str->ReadDword(Offset);
	if (StrRefCount >= ieDword(ieStrRef::OVERRIDE_START)) {
		Log(ERROR, "TLKImporter", "Too many strings ({}), increase OVERRIDE_START.", StrRefCount);
		return false;
	}

	FindLetters();
	if (GetString(ieStrRef(1)).back() == u'\n') {
		hasEndingNewline = true;
	}
	LoadCorrections();

	return true;
}

// The pictures of the game fonts have the letters of the language of the game: they need no encoding. A font from a
// TTF file needs it. Each language has letters at codes that the texts of the other languages do not use.
void TLKImporter::FindLetters()
{
	if (core->TLKEncoding.encoding != EncodingStruct().encoding) return;

	std::string sample(std::min<strpos_t>(1 << 20, str->Size() - std::min<strpos_t>(Offset, str->Size())), '\0');
	if (sample.empty() || str->Seek(Offset, GEM_STREAM_START) == GEM_ERROR) return;
	str->Read(&sample[0], sample.size());

	std::array<size_t, 256> count {};
	for (const char c : sample) count[static_cast<uint8_t>(c)]++;
	const auto sum = [&count](int first, int last) {
		return std::accumulate(count.begin() + first, count.begin() + last + 1, size_t(0));
	};
	const size_t latin = sum('a', 'z') + sum('A', 'Z');
	const size_t middle = sum(0x80, 0xbf);
	const size_t high = sum(0xc0, 0xff);
	// Polish has letters at 0xb3 and 0xb9, Czech at 0x9a and 0x9e. In a western text, these are small digits and letters
	// of other languages. Hungarian has a letter at 0xf5. Portuguese has one there too, but more at 0xe3.
	const size_t central = count[0xb9] + count[0xb3] + count[0x9a] + count[0x9e];
	const bool hungarian = count[0xf5] * 300 > latin && count[0xf5] > 2 * count[0xe3];
	// The letters without a dot and with a tail. In a western text, they are letters of Iceland.
	const size_t turkish = count[0xfd] + count[0xfe] + count[0xf0];

	auto& letters = core->TLKEncoding.letters;
	if (high > latin && high > 10 * middle) {
		letters = EncodingStruct::Letters::Cyrillic;
		Log(MESSAGE, "TLKImporter", "The texts have Cyrillic letters.");
	} else if ((central * 200 > latin || hungarian) && middle < latin / 4 && high < latin / 2) {
		letters = EncodingStruct::Letters::Central;
		Log(MESSAGE, "TLKImporter", "The texts have letters of Central Europe.");
	} else if (count[0xfd] * 100 > latin && count[0xfe] * 200 > latin && turkish > 2 * middle && high < latin / 2) {
		letters = EncodingStruct::Letters::Turkish;
		Log(MESSAGE, "TLKImporter", "The texts have Turkish letters.");
	}
}

// The table tlkfix.2da has a text number, the wrong word and the correct word in each row.
// The classic games keep the original texts.
void TLKImporter::LoadCorrections()
{
	corrections.clear();
	// only the modded game (BGT) has this area
	if (!gamedata->Exists("ar7200", IE_ARE_CLASS_ID, true)) return;

	AutoTable table = gamedata->LoadTable("tlkfix", true);
	if (!table) return;

	for (TableMgr::index_t row = 0; row < table->GetRowCount(); ++row) {
		corrections[table->QueryFieldAsStrRef(row, 0)] = { StringFromUtf8(table->QueryField(row, 1)), StringFromUtf8(table->QueryField(row, 2)) };
	}
}

// A text that does not have the wrong word does not change.
void TLKImporter::CorrectSpelling(ieStrRef strref, String& string) const
{
	auto found = corrections.find(strref);
	if (found == corrections.end()) return;

	const String& wrong = found->second.first;
	size_t pos = string.find(wrong);
	if (!wrong.empty() && pos != String::npos) {
		string.replace(pos, wrong.length(), found->second.second);
	}
}

/* -1	 - GABBER
		0	 - PROTAGONIST
		1-9 - PLAYERx
*/
static inline const Actor* GetActorFromSlot(int slot)
{
	if (slot == -1) {
		const GameControl* gc = core->GetGameControl();
		const Actor* act = nullptr;
		if (gc) {
			act = gc->dialoghandler->GetSpeaker();
		}
		return act;
	}
	const Game* game = core->GetGame();
	if (!game) {
		return nullptr;
	}
	if (slot == 0) {
		return game->GetPC(0, false); //protagonist
	}
	return game->FindPC(slot);
}

String TLKImporter::Gabber() const
{
	const Actor* act = core->GetGameControl()->dialoghandler->GetSpeaker();
	if (act) {
		return act->GetName();
	}
	return u"?";
}

String TLKImporter::CharName(int slot) const
{
	const Actor* act = GetActorFromSlot(slot);
	if (act) {
		return act->GetName();
	}
	if (!act) {
		act = core->GetFirstSelectedActor();
		if (act) return act->GetName();
	}
	return u"?";
}

ieStrRef TLKImporter::ClassStrRef(int slot) const
{
	int clss = 0;
	const Actor* act = GetActorFromSlot(slot);
	if (act) {
		clss = act->GetActiveClass();
	}

	AutoTable tab = gamedata->LoadTable("classes");
	if (!tab) {
		return ieStrRef::INVALID;
	}
	TableMgr::index_t row = tab->FindTableValue("ID", clss, 0);
	const auto& rowName = tab->GetRowName(row);
	return tab->QueryFieldAsStrRef(rowName, "NAME_REF");
}

ieStrRef TLKImporter::RaceStrRef(int slot) const
{
	int race = 0;
	const Actor* act = GetActorFromSlot(slot);
	if (act) {
		race = act->GetStat(IE_RACE);
	}

	AutoTable tab = gamedata->LoadTable("racetext");
	if (!tab) {
		return ieStrRef::INVALID;
	}
	TableMgr::index_t row = tab->FindTableValue("ID", race, 0);
	const auto& raceName = tab->GetRowName(row);
	return tab->QueryFieldAsStrRef(raceName, "NAME");
}

ieStrRef TLKImporter::GenderStrRef(int slot, ieStrRef malestrref, ieStrRef femalestrref) const
{
	const Actor* act = GetActorFromSlot(slot);
	if (act && (act->GetStat(IE_SEX) == SEX_FEMALE)) {
		return femalestrref;
	}
	return malestrref;
}

//if this function returns nullptr then it is not a built in token
String TLKImporter::BuiltinToken(const ieVariable& Token)
{
	//these are gender specific tokens, they are customisable by gender.2da
	auto lookup = gtmap.find(Token);
	if (lookup != gtmap.cend()) {
		const auto& entry = lookup->second;
		return GetString(GenderStrRef(entry.type, entry.male, entry.female));
	}

	//these are hardcoded, all engines are the same or don't use them
	if (Token == "DAYANDMONTH") {
		ieDword dayandmonth = core->GetDictionary().Get("DAYANDMONTH", 0);
		//preparing sub-tokens
		core->GetCalendar()->GetMonthName((int) dayandmonth);
		return GetString(ieStrRef::DAYANDMONTH, STRING_FLAGS::RESOLVE_TAGS);
	}

	if (Token == "FIGHTERTYPE") {
		return GetString(ieStrRef::FIGHTERTYPE, STRING_FLAGS::NONE);
	}
	if (Token == "CLASS") {
		//allow this to be used by direct setting of the token
		ieStrRef strref = ClassStrRef(-1);
		return GetString(strref, STRING_FLAGS::NONE);
	}

	if (Token == "RACE") {
		return GetString(RaceStrRef(-1), STRING_FLAGS::NONE);
	}

	// handle Player10 (max for MaxPartySize), then the rest
	if (Token == "PLAYER10") {
		return CharName(10);
	}
	if (Token.BeginsWith("PLAYER")) {
		return CharName(Token[6] - '1');
	}

	if (Token == "GABBER") {
		return Gabber();
	}
	if (Token == "CHARNAME") {
		return CharName(charname);
	}
	if (Token == "PRO_CLASS") {
		return GetString(ClassStrRef(0), STRING_FLAGS::NONE);
	}
	if (Token == "PRO_RACE") {
		return GetString(RaceStrRef(0), STRING_FLAGS::NONE);
	}
	if (Token == "MAGESCHOOL") {
		//this is subject to change, the row number in magesch.2da, default value is 0 (generalist)
		ieDword row = core->GetDictionary().Get("MAGESCHOOL", 0);
		AutoTable tm = gamedata->LoadTable("magesch");
		if (tm) {
			ieStrRef value = tm->QueryFieldAsStrRef(row, 2);
			return GetString(value, STRING_FLAGS::NONE);
		}
	}
	if (Token == "TM") {
		return u"\x99";
	}

	return u"";
}

// check if there's a user-defined token in tokentxt.2da
String TLKImporter::ExternalToken(const ieVariable& token) const
{
	static AutoTable tokenTable = gamedata->LoadTable("tokentxt", true);
	if (!tokenTable) return u"";

	int tokenCount = static_cast<int>(tokenTable->GetRowCount());
	for (int idx = 0; idx < tokenCount; ++idx) {
		const auto& name = tokenTable->QueryField(idx, 0);
		if (token != name) continue;

		// set to non-zero for protagonist (Player1) tokens, set to zero for current talker tokens
		int protagonist = tokenTable->QueryFieldSigned<int>(idx, 1);
		int32_t stat = tokenTable->QueryFieldSigned<int32_t>(idx, 2);
		int32_t value = tokenTable->QueryFieldSigned<int32_t>(idx, 3);
		int cmp = tokenTable->QueryFieldSigned<int>(idx, 4);
		String trueStr = StringFromUtf8(tokenTable->QueryField(idx, 5));
		String falseStr = StringFromUtf8(tokenTable->QueryField(idx, 6));

		const Actor* speaker = core->GetGameControl()->dialoghandler->GetSpeaker();
		if (protagonist != 0) speaker = core->GetGame()->GetPC(0, false);
		if (!speaker) continue;
		stat = speaker->GetStat(stat);
		if (cmp) {
			return stat < value ? trueStr : falseStr;
		} else {
			return stat == value ? trueStr : falseStr;
		}
	}
	return u"";
}

String TLKImporter::ResolveTags(const String& source)
{
	const size_t strLen = source.length();
	auto mystrncpy = [&source, &strLen](ieVariable& tok, size_t idx, wchar_t delim) {
		auto dest = tok.begin();
		auto maxlength = std::min(sizeof(ieVariable) - 1, strLen);
		while (idx < source.length() && (source[idx] != delim) && maxlength) {
			char chr = source[idx++];
			if (chr != u' ') *dest++ = chr;
			--maxlength;
		}
		*dest = '\0';
		return idx;
	};

	ieVariable Token;
	String dest;
	for (size_t i = 0; source[i]; i++) {
		auto srcch = source[i];
		if (srcch == u'<') {
			i = mystrncpy(Token, i + 1, u'>');
			String resolvedToken = BuiltinToken(Token);
			if (resolvedToken.empty()) {
				resolvedToken = ExternalToken(Token);
			}
			if (resolvedToken.empty()) {
				auto& tokens = core->GetTokenDictionary();
				auto lookup = tokens.find(Token);
				if (lookup != tokens.cend()) {
					dest.append(lookup->second);
				}

			} else {
				dest.append(resolvedToken);
			}
		} else if (srcch == u'%' && i + 1 <= strLen - 1) {
			// also resolve format strings
			// we assume they are % followed by a single character
			auto nextch = source[i + 1];
			// we are going to only work with %d
			// the originals dont seem to use anything else so we will play it safe
			if (nextch != u'd') {
				dest.push_back(srcch);
			} else {
				dest.append(u"{}");
				++i;
			}
		} else if (srcch == u'[') {
			// voice actor directives
			i = source.find_first_of(u']', i + 1);
			if (i == String::npos) break;
		} else {
			dest.push_back(srcch);
		}
	}
	return dest;
}

ieStrRef TLKImporter::UpdateString(ieStrRef strref, const String& newvalue)
{
	if (!OverrideTLK) {
		Log(ERROR, "TLKImporter", "Custom string is not supported by this game format.");
		return ieStrRef::INVALID;
	}

	return OverrideTLK->UpdateString(strref, newvalue);
}

bool TLKImporter::IsCustomString(ieStrRef strref) const
{
	return strref >= ieStrRef::OVERRIDE_START || (strref >= ieStrRef::BIO_START && strref <= ieStrRef::BIO_END);
}

String TLKImporter::GetSavedString(ieStrRef strref, std::unique_ptr<DataStream> toh, std::unique_ptr<DataStream> tot) const
{
	CTlkOverride saved;
	if (!saved.Init(std::move(toh), std::move(tot))) {
		return u"";
	}

	size_t length;
	char* cstr = saved.ResolveAuxString(strref, length);
	String string = StringFromTLK(StringView(cstr, length));
	free(cstr);
	if (hasEndingNewline) {
		RTrim(string, u"\n");
	}
	return string;
}

String TLKImporter::GetString(ieStrRef strref, STRING_FLAGS flags)
{
	String string;
	bool empty = !(flags & STRING_FLAGS::ALLOW_ZERO) && !strref;
	ieWord type;
	ResRef SoundResRef;

	if (empty || IsCustomString(strref)) {
		if (OverrideTLK) {
			size_t Length;
			char* cstr = OverrideTLK->ResolveAuxString(strref, Length);
			string = StringFromTLK(StringView(cstr, Length));
			free(cstr);
		}
		type = 0;
		SoundResRef.Reset();
	} else {
		ieDword Volume, Pitch, StrOffset;
		ieDword l;
		if (str->Seek(18 + (ieDword(strref) * 0x1A), GEM_STREAM_START) == GEM_ERROR) {
			return u"";
		}
		str->ReadWord(type);
		str->ReadResRef(SoundResRef);
		// volume and pitch variance fields are known to be unused at minimum in bg1
		str->ReadDword(Volume);
		str->ReadDword(Pitch);
		str->ReadDword(StrOffset);
		str->ReadDword(l);

		if (l == 0) {
			return u"";
		}

		if (type & 1) {
			if (str->Seek(StrOffset + Offset, GEM_STREAM_START) == GEM_ERROR) {
				return u"";
			}
			std::string mbstr(l, '\0');
			str->Read(&mbstr[0], l);
			string = StringFromTLK(mbstr);
			CorrectSpelling(strref, string);
		}
	}

	if (bool(flags & STRING_FLAGS::RESOLVE_TAGS) || (type & 4)) {
		string = ResolveTags(string);
	}
	if ((type & 2) && bool(flags & STRING_FLAGS::SOUND) && !SoundResRef.IsEmpty()) {
		// Narrator's error announcements (ambush, incomplete party)
		SFXChannel channel = SoundResRef.BeginsWith("ERROR") ? SFXChannel::Narrator : SFXChannel::Dialog;
		auto config = core->GetAudioSettings().ConfigPresetDialog(channel);

		bool speech = bool(flags & STRING_FLAGS::SPEECH);
		if (speech) {
			bool interrupt = uint32_t(flags & STRING_FLAGS::ALLOW_ZERO) == 0;
			core->GetAudioPlayback().PlaySpeech(SoundResRef, config, interrupt);
			core->strrefHandle.reset();
		} else {
			core->strrefHandle = core->GetAudioPlayback().Play(SoundResRef, config);
		}
	}
	if (bool(flags & STRING_FLAGS::STRREFON)) {
		string = fmt::format(u"{}: {}", ieDword(strref), string);
	}
	if (hasEndingNewline) {
		RTrim(string, u"\n");
	}
	return string;
}

bool TLKImporter::HasAltTLK() const
{
	// only English (language id 0) has no alt files
	return Language;
}

StringBlock TLKImporter::GetStringBlock(ieStrRef strref, STRING_FLAGS flags)
{
	bool empty = !(flags & STRING_FLAGS::ALLOW_ZERO) && !strref;
	if (empty) {
		return StringBlock();
	}
	ieWord type;
	if (str->Seek(18 + (ieDword(strref) * 0x1A), GEM_STREAM_START) == GEM_ERROR) {
		return StringBlock();
	}
	str->ReadWord(type);
	ResRef soundRef;
	str->ReadResRef(soundRef);
	return StringBlock(GetString(strref, flags), soundRef);
}

#include "plugindef.h"

GEMRB_PLUGIN(0xBB6F380, "TLK File Importer")
PLUGIN_CLASS(IE_TLK_CLASS_ID, TLKImporter)
END_PLUGIN()
