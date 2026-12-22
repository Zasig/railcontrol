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

#include <string>

#include "DataModel/Object.h"
#include "DataTypes.h"

namespace DataModel
{
	// A wagon is a vehicle without decoder (passenger coach, freight wagon, ...).
	// Wagons are part of a train (a multiple unit with wagons): their length is added to the train length
	// and their train type gives the train type of the train.
	class Wagon : public Object
	{
		public:
			Wagon(const Wagon&) = delete;
			Wagon& operator=(const Wagon&) = delete;

			// the manager is not used, the signature is needed to create the object in the manager
			inline Wagon(__attribute__((unused)) const void* manager, const WagonID wagonID)
			:	Object(wagonID),
				length(0),
				trainType(TrainTypeUnknown)
			{
			}

			inline Wagon(const std::string& serialized)
			:	Wagon(nullptr, WagonNone)
			{
				Deserialize(serialized);
			}

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeWagon;
			}

			std::string Serialize() const override;
			void Deserialize(const std::string& serialized) override;

			inline Length GetLength() const
			{
				return length;
			}

			inline void SetLength(const Length length)
			{
				this->length = length;
			}

			inline TrainType GetTrainType() const
			{
				return trainType;
			}

			inline void SetTrainType(const TrainType trainType)
			{
				this->trainType = trainType;
			}

			inline const std::string& GetImage() const
			{
				return image;
			}

			inline void SetImage(const std::string& image)
			{
				this->image = image;
			}

		private:
			Length length;
			TrainType trainType;
			std::string image;
	};
} // namespace DataModel
