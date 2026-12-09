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

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "DataModel/Object.h"
#include "DataModel/Relation.h"
#include "DataTypes.h"
#include "Logger/Logger.h"

class Manager;

namespace DataModel
{
	// A macro is a stored list of steps (relations of type RelationTypeMacroStep) that is executed on request:
	// switch accessories, switches, signals and turntables, execute routes and other macros, pause,
	// switch functions of a given loco and the booster.
	class Macro : public Object
	{
		public:
			// a macro step of a loco stores the function in the upper bits and the state in the lower 7 bits of the data
			static const unsigned int LocoFunctionShift = 7;
			static const Relation::Data LocoStateMask = 0x7F;
			static const Delay StepDelay = 100; // ms between two accessory steps

			Macro() = delete;
			Macro(const Macro&) = delete;
			Macro& operator=(const Macro&) = delete;

			inline Macro(Manager* manager, const MacroID macroID)
			:	Object(macroID),
				manager(manager),
				running(0)
			{
			}

			inline Macro(Manager* manager, const std::string& serialized)
			:	Macro(manager, MacroNone)
			{
				Deserialize(serialized);
			}

			virtual ~Macro();

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeMacro;
			}

			std::string Serialize() const override;
			void Deserialize(const std::string& serialized) override;

			// returns false if the macro is running
			bool AssignSteps(const std::vector<Relation*>& newSteps);

			inline const std::vector<Relation*>& GetSteps() const
			{
				return steps;
			}

			// marks the macro as running, a running macro can not be changed or deleted
			void Begin();

			// executes all steps of a macro marked by Begin(), returns after the last step
			void ExecuteBegun(Logger::Logger* logger);

			inline bool IsRunning() const
			{
				return running > 0;
			}

			bool UsesObject(const ObjectIdentifier& identifier) const;

			static inline Relation::Data LocoStepData(const ObjectID function, const Relation::Data state)
			{
				return static_cast<Relation::Data>((function << LocoFunctionShift) | (state & LocoStateMask));
			}

		private:
			static void DeleteSteps(std::vector<Relation*>& steps);

			Manager* manager;
			mutable std::mutex stepsMutex;
			std::vector<Relation*> steps;
			std::atomic<unsigned int> running;
	};
} // namespace DataModel
