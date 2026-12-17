#include "CoSave.h"

#include "Character.h"
#include "Inventory.h"
#include "Magic.h"
#include "Settings.h"

// One co-save for the whole plugin. SKSE gives a plugin one set of callbacks, so this hub owns them and hands each
// record to the module that owns its type: the pack (GRID, BELT, BLT2), the character (CHR*) and magic (MAG1). A record nobody owns is
// skipped (an older or newer build's record), never misread by the wrong module.
namespace Ashan::CoSave
{
	namespace
	{
		constexpr std::uint32_t kUid = 'ASHN';

		std::string TypeName(std::uint32_t a_t)
		{
			std::string s(4, ' ');
			for (int i = 0; i < 4; ++i) {
				const char c = static_cast<char>((a_t >> (8 * (3 - i))) & 0xFF);
				s[i] = (c >= 32 && c < 127) ? c : '?';
			}
			return s;
		}

		void OnSave(SKSE::SerializationInterface* a_s)
		{
			if (Settings::GetUI().enable) {
				Inv::Save(a_s);
				Magic::Save(a_s);
			}
			if (Settings::GetCharacter().enable) {
				Char::Save(a_s);
			}
		}

		void OnLoad(SKSE::SerializationInterface* a_s)
		{
			const bool inv = Settings::GetUI().enable, chr = Settings::GetCharacter().enable;
			if (inv) {
				Inv::BeginLoad();
				Magic::BeginLoad();
			}
			if (chr) {
				Char::BeginLoad();
			}
			std::uint32_t type, version, length;
			int           unknown = 0;
			while (a_s->GetNextRecordInfo(type, version, length)) {
				if (inv && Inv::OwnsRecord(type)) {
					Inv::LoadRecord(a_s, type, version);
				} else if (inv && Magic::OwnsRecord(type)) {
					Magic::LoadRecord(a_s, type, version, length);
				} else if (chr && Char::OwnsRecord(type)) {
					Char::LoadRecord(a_s, type, version, length);
				} else if (++unknown <= 8) {
					SKSE::log::info("co-save: record '{}' v{} ({} bytes) has no owner in this build - skipped", TypeName(type), version, length);
				}
			}
			if (inv) {
				Inv::EndLoad();
				Magic::EndLoad();
			}
			if (chr) {
				Char::EndLoad();
			}
		}

		void OnRevert(SKSE::SerializationInterface*)
		{
			if (Settings::GetUI().enable) {
				Inv::Revert();
				Magic::Revert();
			}
			if (Settings::GetCharacter().enable) {
				Char::Revert();
			}
		}
	}

	void Install()
	{
		if (!Settings::GetUI().enable && !Settings::GetCharacter().enable) {
			return;
		}
		if (auto* s = SKSE::GetSerializationInterface()) {
			s->SetUniqueID(kUid);
			s->SetSaveCallback(OnSave);
			s->SetLoadCallback(OnLoad);
			s->SetRevertCallback(OnRevert);
			SKSE::log::info("co-save: hub installed (pack {}, character {})", Settings::GetUI().enable ? "on" : "off",
				Settings::GetCharacter().enable ? "on" : "off");
		}
	}
}
