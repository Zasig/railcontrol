/*
RailControl - Model Railway Control Software

Copyright (c) 2017-2026 by Teddy / Dominik Mahrer - www.railcontrol.org

RailControl is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

RailControl is distributed in the hope that it will be useful, but
WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with RailControl; see the file LICENCE. If not see
<http://www.gnu.org/licenses/>.
*/

#pragma once

#include <map>
#include <string>

#include "DataModel/AccessoryBase.h"
#include "DataModel/LayoutItem.h"
#include "DataModel/LockableItem.h"
#include "DataTypes.h"
#include "Languages.h"

class Manager;

namespace DataModel
{
	// A turntable with numbered positions (track connections). Position 1 is switched with the address of the
	// turntable and port red, position 2 with port green, position 3 with the next address and port red and so on
	// (like the Maerklin 7686 turntable decoder, where the address of position 1 has to be entered).
	// The accessory state of the turntable is its current position, 0 is unknown.
	class Turntable : public AccessoryBase, public LayoutItem, public LockableItem
	{
		public:
			static const unsigned char MaxPositions = 48;
			static const unsigned char DefaultPositions = 48;
			static const unsigned short DefaultTurnDuration = 10; // seconds

			Turntable() = delete;
			Turntable(const Turntable&) = delete;
			Turntable& operator=(const Turntable&) = delete;

			inline Turntable(__attribute__((unused)) const Manager* const manager, const TurntableID turntableID)
			:	AccessoryBase(),
				LayoutItem(turntableID),
				LockableItem(),
				positions(DefaultPositions),
				turnDuration(DefaultTurnDuration)
			{
			}

			inline Turntable(const Manager* const manager, const std::string& serialized)
			:	Turntable(manager, TurntableNone)
			{
				Deserialize(serialized);
			}

			virtual ~Turntable()
			{
			}

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeTurntable;
			}

			inline std::string GetLayoutType() const override
			{
				return Languages::GetText(Languages::TextTurntable);
			}

			std::string Serialize() const override;

			using HardwareHandle::Deserialize;
			void Deserialize(const std::string& serialized) override;

			inline unsigned char GetPositions() const
			{
				return positions;
			}

			inline void SetPositions(const unsigned char positions)
			{
				this->positions = (positions == 0 || positions > MaxPositions) ? DefaultPositions : positions;
			}

			inline unsigned short GetTurnDuration() const
			{
				return turnDuration;
			}

			inline void SetTurnDuration(const unsigned short turnDuration)
			{
				this->turnDuration = turnDuration;
			}

			inline bool IsValidPosition(const AccessoryState position) const
			{
				return position >= 1 && position <= positions;
			}

			// address and port of a position, 0 for an invalid position
			inline Address GetPositionAddress(const AccessoryState position) const
			{
				return IsValidPosition(position) ? GetAddress() + ((position - 1) >> 1) : AddressNone;
			}

			inline AccessoryState GetPositionPort(const AccessoryState position) const
			{
				return static_cast<AccessoryState>((position - 1) & 0x01);
			}

			bool UsesAddress(const Address address) const;

		private:
			unsigned char positions;
			unsigned short turnDuration;
	};
} // namespace DataModel
