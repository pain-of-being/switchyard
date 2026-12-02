#include "EventModel.h"
#include <fstream>
#include <iostream>
int main(int argc, char **argv)
{
    EventModel::Model model;
    if (argc != 3 || !model.Load(argv[1]))
        return 1;
    std::ifstream in(argv[2]);
    int event = 0, rows = 0;
    double error = 0;
    while (in >> event)
    {
        std::array<float, 99> obs{};
        for (float &v : obs)
            if (!(in >> v))
                return 2;
        auto scores = model.Predict(obs.data(), event);
        for (int i = 1; i < 5; i++)
        {
            double target;
            if (!(in >> target))
                return 3;
            error = std::max(error, std::abs(target - scores[i]));
        }
        ++rows;
    }
    std::cout << rows << " probes, maximum absolute error " << error << '\n';
    return rows && error < 2.e-5 ? 0 : 4;
}
