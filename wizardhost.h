#pragma once

class QWidget;

class WizardHost
{
public:
    virtual ~WizardHost() = default;
    virtual QWidget *dialogParent() const = 0;
    virtual QWidget *pageWidget(int step) const = 0;

    class BusyScope
    {
    public:
        explicit BusyScope(WizardHost &host) : host(host), wasBusy(host.exchangeBusy(true)) {}
        ~BusyScope() { host.exchangeBusy(wasBusy); }
        BusyScope(const BusyScope &) = delete;
        BusyScope &operator=(const BusyScope &) = delete;

    private:
        WizardHost &host;
        bool wasBusy;
    };

private:
    // Return the previous state so nested scopes restore their caller's lock.
    virtual bool exchangeBusy(bool busy) = 0;
};
